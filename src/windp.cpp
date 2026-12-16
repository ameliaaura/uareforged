#include <inttypes.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <algorithm>
#include "includes.h"
#include "system/inpt.h"
#include "windp.h"
#include "coop_page.h"
#include "log_mask.h"
#include "button.h"
#include "yw_net.h"
#include "yw_internal.h"
#include "system/inivals.h"
#include "locale/locale.h"
#include "net_join.h"
#include "version.h"
#include "join_target.h"
#include "local6.h"

#ifndef UA_BUILD_ID
#define UA_BUILD_ID "dev"
#endif

const char *SERV_STR = "UA:SOURCE TEST NETWORK";

namespace {

// This game's identity at join (net_join.h): protocol, the version players see, the exact build.
std::string LocalJoinIdent(bool shared)
{
    std::string build = UA_BUILD_ID;
#ifdef UA_TEST_HOOKS
    // Test aid: pretend to be another build (refusal tests of the network smoke test)
    if ( const char *b = getenv("UA_TEST_NET_BUILD") )
        if ( b[0] )
            build = b;
#endif
    return NetJoin::MakeIdent(NetJoin::kProtocol, Common::VersionText(), build, shared ? NetJoin::kSharedCap : "");
}

// The UDP port of network games: 61234 (test builds may use another one, UA_TEST_NET_PORT, so several test runs on
// one machine cannot meet)
uint16_t NetPort()
{
#ifdef UA_TEST_HOOKS
    if ( const char *p = getenv("UA_TEST_NET_PORT") )
    {
        const long v = strtol(p, nullptr, 10);
        if ( v > 1024 && v < 65536 )
            return (uint16_t)v;
    }
#endif
    return 61234;
}

// The host's join decision (net_join.h), in the network library's error codes
uint8_t WindpJoinCheck(const std::string &hostIdent, const std::string &guestIdent, bool open, bool hasSlot)
{
    switch ( NetJoin::CheckJoin(hostIdent, guestIdent, open, hasSlot) )
    {
    case NetJoin::REFUSE_NONE: return 0;
    case NetJoin::REFUSE_STARTED: return ZNDNet::ERR_CONN_CLOSED;
    case NetJoin::REFUSE_FULL: return ZNDNet::ERR_CONN_FULL;
    default: return ZNDNet::ERR_CONN_VERSION;
    }
}

}

size_t NC_STACK_windp::Init(IDVList &stak)
{
    if ( !NC_STACK_network::Init(stak))
        return 0;

    if (!init())
    {
        Delete();
        return 0;
    }

    System::IniConf::ReadFromNucleusIni();
    guaranteed_md = System::IniConf::NetGmode.Get<int>();
    version_check = System::IniConf::NetVersionCheck.Get<bool>();
    debug = System::IniConf::GameDebug.Get<bool>();
    return 1;
}

void NC_STACK_windp::_clear()
{
    for(int i = 0; i < MAX_PROVIDERS; i++)
        providers[i].clear();

    connType = 0;
    
    _hasLobby = false;
    _myName = "";
    
    _nextUsersGet = 0;
    _nextSessionsGet = 0;
    
    _sesID = 0;
    _sesName = "";

    version_ident = "";
    version_check = 0;

    norm_block = NULL;

    norm_size = 0;

    guaranteed_md = 0;

    debug = 0;

    zcli = NULL;
    zhost = NULL;
    zcon = NULL;
}

bool NC_STACK_windp::init()
{
    _clear();

    norm_block = (char *)malloc(0x10000);
    if (!norm_block)
    {
        deinit();
        return false;
    }

    norm_size = 0x10000;

    broadcastBuff.resize(CONF_SEND_SIZE);

    if (broadcastBuff.empty())
    {
        deinit();
        return false;
    }

    return true;
}

void NC_STACK_windp::deinit()
{

}

size_t NC_STACK_windp::Deinit()
{
    return NC_STACK_nucleus::Deinit();
}


static bool s_host6Open = false;   // HostIPv6Open: the current host's IPv6 socket

bool NC_STACK_windp::HostIPv6Open()
{
    return s_host6Open;
}

// IPv6 is off for this run (test builds: UA_TEST_NO_IPV6=1; a pair compared with an IPv4-only build)
bool NC_STACK_windp::NoIPv6()
{
#ifdef UA_TEST_HOOKS
    return getenv("UA_TEST_NO_IPV6") != nullptr;
#else
    return false;
#endif
}

size_t NC_STACK_windp::SetMode(bool hosting)
{
    s_host6Open = false;
    if (hosting)
    {
        connType = 1;
        zhost = new ZNDNet::ZNDSingle(SERV_STR);
        zcon = zhost;
    }
    else
    {
        connType = 2;
        zcli = new ZNDNet::ZNDClient(SERV_STR);
        zcon = zcli;
        _cliUsed = false;
    }
    // every new transport attempt starts without the co-op capability and without a join secret: only the co-op page
    // sets them, for its own attempt, after this (a failed or abandoned co-op attempt can never leave them on for an
    // ordinary game)
    _joinCaps.NewAttempt();
    _joinSecret.clear();
    _joinSecretRule = ZNDNet::ZNDNet::SECRET_EVERYONE;
    _connPort = 0;
    _connLocalPort = 0;
    _conn6 = ZNDNet::NetAddr();
    _connHome = 0;
    _connHomeNow = false;
    _connPending = false;
    ApplyJoinIdent();
    _kickReason = 0;
    _endLatched = false;
    _endCause = _endKick = 0;
    return 1;
}

void NC_STACK_windp::SetSharedJoin(bool shared)
{
    if ( shared )
        _joinCaps.CoopAttempt();
    else
        _joinCaps.Reset();
    ApplyJoinIdent();
    if ( zhost )
    {
        zhost->SetReasonedTimeout(_joinCaps.shared);   // a co-op host tells a player it stops hearing why
        zhost->SetSmallRelay(_joinCaps.shared);        // ... and passes on only small broadcasts (chat) between players
    }
}

void NC_STACK_windp::SetJoinSecret(const std::string &secret)
{
    _joinSecret = secret;
    ApplyJoinIdent();
}

void NC_STACK_windp::SetHomeAsk(ZNDNet::ZNDNet::HomeAskFn fn)
{
    _homeAsk = fn;
    if ( zcon )
        zcon->SetHomeAsk(fn);
}

void NC_STACK_windp::SetJoinSecretRule(int rule)
{
    _joinSecretRule = rule;
    if ( zcon )
        zcon->SetJoinSecretRule(rule);
}

std::string NC_STACK_windp::LocalIdent()
{
    return LocalJoinIdent(false);
}

void NC_STACK_windp::ApplyJoinIdent()
{
    _joinIdent = LocalJoinIdent(_joinCaps.shared);
    std::string secret = _joinSecret;
#ifdef UA_TEST_HOOKS
    // test builds: a join secret this game requires as a host, or sends as a joiner, in place of the co-op page's
    if ( const char *s = getenv("UA_TEST_JOIN_SECRET") )
        secret = s;
#endif
    if ( zcon )
    {
        zcon->SetJoinIdent(_joinIdent);
        zcon->SetJoinSecret(secret);
        zcon->SetJoinSecretRule(_joinSecretRule);
        zcon->SetHomeAsk(_homeAsk);
#ifdef UA_TEST_HOOKS
        // test builds: UA_TEST_LOOPBACK_OUTSIDE=1 makes a host count loopback joiners as outside the home (one computer
        // standing in for a friend outside)
        zcon->SetLoopbackOutside(getenv("UA_TEST_LOOPBACK_OUTSIDE") != nullptr);
#endif
    }
#ifdef UA_TEST_HOOKS
    // test builds: UA_TEST_CLOSED_ROUTER=1 makes a host stand behind a router that lets in only the addresses it sent
    // to (the STUN servers asked, the friend its pasted reply code named): a join without the reply code never arrives
    if ( zhost )
        zhost->rendezvous.TestClosedRouter(getenv("UA_TEST_CLOSED_ROUTER") != nullptr);
#endif
    if ( zhost )
        zhost->SetJoinCheck(WindpJoinCheck);
}

size_t NC_STACK_windp::GetMode()
{
    return connType;
}

void NC_STACK_windp::SetWantedName(const std::string &name)
{
    _myName = name;
}

std::string NC_STACK_windp::GetMyName()
{
    return _myName;
}

bool NC_STACK_windp::Connect(const std::string &connString)
{
    if ( !ConnectBegin(connString, 0) )
        return false;
    for ( ;; )
    {
        SDL_Delay(5);
        const int r = ConnectStep();
        if ( r != 0 )
            return r > 0;
    }
}

// Reserve the same local sockets that the join will use after the lookup.
bool NC_STACK_windp::ProbeJoinSocket()
{
    if ( !zcli || _cliUsed ) return false;
    ZNDNet::NetAddr source;
    if ( !NoIPv6() )
    {
        std::vector<Local6::Addr> list;
        Local6::Addr system, pick;
        std::string why;
        bool haveSystem = false;
        if ( Local6::Gather(&list, &system, &haveSystem, &why) && Local6::Pick(haveSystem ? &system : nullptr, list, &pick) )
            source = ZNDNet::NetAddr::V6(pick.ip, 0);
    }
    return zcli->ProbeSocket(source);
}

// The join's start: the host looked up and the transport started; ConnectStep follows it. waitMs: how long it waits for
// the host (0: CONF_CONN_WAIT, the ordinary join; a join without router setup waits for the host's player to paste the
// reply code). The port is the game's, or the one SetConnectPort gave (an internet code's outside port).
bool NC_STACK_windp::ConnectBegin(const std::string &connString, uint32_t waitMs)
{
    if (connType != 2)
        return false;
    
    ClearRefusal();

    // a text that reads as an invite code is never looked up as a host name: it may hold a hosted game's join key, and a
    // name lookup sends it to a name server (src/join_target.h CodeLike; the co-op page reads such a text as a code
    // before it gets here, this catches every other box)
    if ( JoinTarget::CodeLike(connString) )
    {
        SetRefusal(NetJoin::REFUSE_NO_ANSWER, std::string());
        return false;
    }

    std::string lookup = connString;
#ifdef UA_TEST_HOOKS
    // test builds: UA_TEST_HOST_ALIAS=<name>=<address> looks <name> up as <address> (a computer name on one computer
    // whose hosts file cannot be changed); after the gate above, so a code is still refused first
    if ( const char *a = getenv("UA_TEST_HOST_ALIAS") )
    {
        const std::string alias = a;
        const size_t eq = alias.find('=');
        if ( eq != std::string::npos && alias.compare(0, eq, connString) == 0 )
            lookup = alias.substr(eq + 1);
    }
#endif

    const uint16_t port = _connPort ? _connPort : NetPort();
    ZNDNet::NetAddr four, six, source;
    const bool dual = (_joinCaps.shared || !_joinSecret.empty()) && !NoIPv6();
    if ( dual && _conn6.Is6() )
    {
        if ( Local6::RouteTo(_conn6, &source) )
            six = _conn6;
        else
            printf("[MP-NET] join: no IPv6 route on this computer: %s\n", connString.empty() ? "the host cannot be reached" : "IPv4 only");
    }
    if ( !lookup.empty() )
    {
        // An invite is already numeric. Never ask DNS for it or discard its IPv6 candidate.
        if ( dual && !_conn6.Is6() && lookup.find_first_not_of("0123456789.") != std::string::npos )
            Local6::ResolveName(lookup, port, &four, &six);
        else
        {
            IPaddress server = {};
            if ( SDLNet_ResolveHost(&server, lookup.c_str(), port) == 0 )
                four = ZNDNet::FromIPaddress(server);
        }
    }
    if ( !four.Is4() && !six.Is6() )
    {
        SetRefusal(NetJoin::REFUSE_NO_ANSWER, std::string());
        return false;
    }

    // A client that tried once (timed out or was refused) cannot start again: build a fresh one
    if ( _cliUsed || !zcli )
    {
        if ( zcli )
        {
            SDL_Delay(100);   // let its worker threads leave their loops
            zcli->Stop();
            delete zcli;
        }
        zcli = new ZNDNet::ZNDClient(SERV_STR);
        zcon = zcli;
        ApplyJoinIdent();
    }
    _cliUsed = true;

    zcli->SetConnectWait(waitMs ? waitMs + 2000 : 0);   // (the transport's own limit a little past this side's)
    zcli->SetLocalPort(_connLocalPort);
    bool started;
    // an internet invite's home-network address (SetConnectHome): at the game's own port, held back until the page
    // releases it (ConnectReleaseHome)
    ZNDNet::NetAddr home;
    if ( _connHome && (_joinCaps.shared || !_joinSecret.empty()) )
        home = ZNDNet::NetAddr::V4(_connHome, NetPort());
    if ( six.Is6() )
    {
        ZNDNet::NetAddr cand[2];
        int n = 0;
        cand[n++] = six;
        if ( four.Is4() )
            cand[n++] = four;
        zcli->SetIPv6(true);
        // For an invite, keep the reply address identical to the source of the join.
        started = zcli->StartCandidates(_myName, cand, n, source, home.Is4() ? &home : nullptr);
    }
    else if ( home.Is4() && four.Is4() )
        started = zcli->StartCandidates(_myName, &four, 1, ZNDNet::NetAddr(), &home);
    else
        started = zcli->Start(_myName, four);
    if ( !started )
    {
        SetRefusal(NetJoin::REFUSE_NO_ANSWER, std::string());
        return false;
    }
    if ( home.Is4() && _connHomeNow )
        zcli->ReleaseHeld();
    _connDeadline = SDL_GetTicks() + (waitMs ? waitMs : (uint32_t)CONF_CONN_WAIT);
    _connAsked = false;
    _connPending = true;
    return true;
}

void NC_STACK_windp::ConnectCancel()
{
    if ( connType == 2 && zcli )
    {
        zcli->CancelProbe();
        zcli->Stop();
        SetRefusal(NetJoin::REFUSE_NONE, std::string());
    }
    _connPending = false;
}

bool NC_STACK_windp::TakeVersionRefusal(std::string *name, std::string *ident)
{
    return zhost && zcon == zhost && zhost->TakeVersionRefusal(name, ident);
}

bool NC_STACK_windp::StunStart(const std::vector<ZNDNet::Stun::Probe::Server> &servers)
{
    if ( !zcon )
        return false;
    std::vector<ZNDNet::Stun::Tid> tids(servers.size());
    for ( ZNDNet::Stun::Tid &t : tids )
        if ( !ZNDNet::Secure::OsRandom(t.b, sizeof(t.b)) )
            return false;   // no transaction ids that cannot be guessed: not asked at all
    zcon->rendezvous.StunStart(zcon->Ticks(), servers, tids);
    return true;
}

ZNDNet::Rendezvous::StunView NC_STACK_windp::StunNow() const
{
    return zcon ? zcon->rendezvous.StunNow() : ZNDNet::Rendezvous::StunView();
}

int NC_STACK_windp::PunchStart(uint32_t ip, uint16_t port, uint32_t freeSeats,
                               const ZNDNet::NetAddr &six, const ZNDNet::NetAddr &local)
{
    if ( !zhost || zcon != zhost )
        return -1;
    return (int)zhost->rendezvous.PunchStart(zhost->Ticks(), ip, port, freeSeats, six, local);
}

void NC_STACK_windp::PunchStop()
{
    if ( zcon )
        zcon->rendezvous.PunchStop();
}

ZNDNet::Rendezvous::PunchesView NC_STACK_windp::PunchNow() const
{
    return zcon ? zcon->rendezvous.PunchNow() : ZNDNet::Rendezvous::PunchesView();
}

uint32_t NC_STACK_windp::PunchesSeen() const
{
    return zcon ? zcon->rendezvous.PunchesSeen() : 0;
}

// one look at a join begun with ConnectBegin: 0 still waiting, 1 joined (as Connect), -1 ended (the refusal is set)
int NC_STACK_windp::ConnectStep()
{
    const int r = ConnectLook();
    if ( r != 0 )
        _connPending = false;
    return r;
}

int NC_STACK_windp::ConnectLook()
{
    if ( connType != 2 || !zcli )
        return -1;
    bool waitConn = true;
    
    {
        // the host's player is being asked to let this computer in: the join waits for the answer (the host refuses by
        // itself 30 s after showing the request, which may wait behind two others: src/netlib/client.h ASK_WAIT)
        if ( zcli->Asking() && !_connAsked )
        {
            _connAsked = true;
            const uint32_t until = SDL_GetTicks() + ZNDNet::ZNDClient::ASK_WAIT + 2000;
            if ( (int32_t)(until - _connDeadline) > 0 )
                _connDeadline = until;
        }
        if ( (int32_t)(SDL_GetTicks() - _connDeadline) > 0 )
        {
            // Nothing came back. If the system refused our sends, say so (e.g. local network access blocked).
            if ( zcli->SendsRefused() )
                SetRefusal(NetJoin::REFUSE_SEND_FAILED, zcli->SendRefusalText());
            else
                SetRefusal(NetJoin::REFUSE_NO_ANSWER, std::string());
            printf("[MP-NET] join: no answer from the host (send failures %u)\n", (unsigned)zcli->SendFailures());
            fflush(stdout);
            zcli->Stop();
            return -1;
        }
        
        for(ZNDNet::Event *evt = zcli->Events_PopSystem(); evt != NULL; evt = zcli->Events_PopSystem())
        {
            switch( evt->type )
            {
                case ZNDNet::EVENT_CONNECTED:
                    {
                        ZNDNet::EventNameID *dat = (ZNDNet::EventNameID *)evt;
                        _myName = dat->name;
                        _hasLobby = dat->value == 1 ? true : false;
                        _myID = dat->id;
                        
                        if (_hasLobby)
                            waitConn = false;
                    }
                    break;
                
                case ZNDNet::EVENT_SESSION_JOIN:
                {
                    ZNDNet::EventNameID *dat = (ZNDNet::EventNameID *)evt;
                    _sesID = dat->id;
                    _sesName = dat->name;
                    waitConn = false;
                    // the host's identity came with the join (zcli->HostID()). The session's member list must be here
                    // too before the join counts as usable: waited for; when it never comes the join fails as
                    // unanswered (the co-op page tries again) instead of leaving a player with no usable list
                    bool listed = false;
                    for ( int i = 0; i < 300 && !listed && !zcli->KickReason(); i++ )
                    {
                        ZNDNet::UserInfoVect u;
                        listed = zcli->GetUsers(u) && !u.empty();
                        if ( !listed )
                            SDL_Delay(10);
                    }
                    if ( !listed && zcli->KickReason() )
                    {
                        // removed while the member list was on its way: the host said why (a friend that arrived at GO:
                        // the game has already started)
                        LatchEnd();
                        if ( !_refusal )
                            SetRefusal(NetJoin::REFUSE_NO_ANSWER, std::string());
                        printf("[MP-NET] join: the host removed this computer while its member list was on its way (reason %d)\n",
                               (int)_kickReason);
                        fflush(stdout);
                        delete evt;
                        zcli->Stop();
                        return -1;
                    }
                    if ( !listed )
                    {
                        printf("[MP-NET] join: the session's member list never came (host %llx): the join is abandoned\n",
                               (unsigned long long)zcli->HostID());
                        fflush(stdout);
                        SetRefusal(NetJoin::REFUSE_NO_ANSWER, std::string());
                        delete evt;
                        zcli->Stop();
                        return -1;
                    }
                }
                break;

                case ZNDNet::EVENT_DISCONNECT:
                case ZNDNet::EVENT_CONNERR:
                    {
                        if ( evt->type == ZNDNet::EVENT_DISCONNECT && zcli && zcli->KickReason() )
                        {
                            // the host removed this joiner and said why (a friend that arrived at GO: the game has
                            // already started; no seat; other mission data)
                            LatchEnd();
                            if ( !_refusal )
                                SetRefusal(NetJoin::REFUSE_NO_ANSWER, std::string());
                            printf("[MP-NET] join: the host removed this computer (reason %d)\n", (int)_kickReason);
                            fflush(stdout);
                        }
                        if ( evt->type == ZNDNet::EVENT_CONNERR )
                        {
                            const ZNDNet::EventNameID *ne = dynamic_cast<ZNDNet::EventNameID *>(evt);
                            switch ( evt->value )
                            {
                            case ZNDNet::ERR_CONN_CLOSED: SetRefusal(NetJoin::REFUSE_STARTED, std::string()); break;
                            case ZNDNet::ERR_CONN_FULL: SetRefusal(NetJoin::REFUSE_FULL, std::string()); break;
                            case ZNDNet::ERR_CONN_NAME: SetRefusal(NetJoin::REFUSE_NAME, std::string()); break;
                            case ZNDNet::ERR_CONN_SECRET: SetRefusal(NetJoin::REFUSE_SECRET, std::string()); break;
                            case ZNDNet::ERR_CONN_DENIED: SetRefusal(NetJoin::REFUSE_DENIED, std::string()); break;
                            case ZNDNet::ERR_CONN_VERSION: SetRefusal(NetJoin::REFUSE_VERSION, ne ? ne->name : std::string()); break;
                            default: SetRefusal(NetJoin::REFUSE_NO_ANSWER, std::string()); break;
                            }
                            printf("[MP-NET] join refused by the host: reason %d (host '%s', this game '%s')\n",
                                   (int)_refusal, _refusal == NetJoin::REFUSE_VERSION ? _refusalDetail.c_str() : "-",
                                   _joinIdent.c_str());
                            fflush(stdout);
                        }
                        delete evt;
                        zcli->Stop();
                        return -1;
                    }
                    break;
                    
                default:
                    break;
            }
            delete evt;
        }
    }
    
    if ( waitConn )
        return 0;

    ReloadUsersList();
    ReloadSessionsList();
    
    return 1;
}

bool NC_STACK_windp::IsConnected()
{
    if (connType != 2)
        return false;
    
    const bool open = zcli->GetStatus() == ZNDNet::NetUser::STATUS_CONNECTED;
    if ( !open )
        LatchEnd();   // seen closed: its cause was written before (src/netlib/client.h EndCause)
    return open;
}

void NC_STACK_windp::LatchEnd()
{
    if ( _endLatched || connType != 2 || !zcli || zcli->EndCause() == ZNDNet::ZNDClient::END_NONE )
        return;
    _endLatched = true;
    _endCause = zcli->EndCause();
    _endKick = zcli->KickReason();
    _kickReason = _endKick;
    // a refusal told on the disconnect: what the joiner shows (its refusal message may not have come)
    if ( _endKick == kKickStarted )
        SetRefusal(NetJoin::REFUSE_STARTED, std::string());
    else if ( _endKick == kKickFull )
        SetRefusal(NetJoin::REFUSE_FULL, std::string());
    else if ( _endKick == kKickData && _refusal != NetJoin::REFUSE_DATA )
        SetRefusal(NetJoin::REFUSE_DATA, std::string());
    static const char *names[] = {"none", "the host left", "the connection was lost", "the host stopped hearing this computer",
                                  "removed by the host", "left behind by the host", "refused by the host"};
    printf("[MP-NET] the connection to the host ended: %s (cause %d, reason %d)\n", names[Ended()], (int)_endCause, (int)_endKick);
    fflush(stdout);
}

NC_STACK_windp::EndKind NC_STACK_windp::Ended()
{
    LatchEnd();
    if ( !_endLatched )
        return END_NONE;
    if ( _endCause == ZNDNet::ZNDClient::END_TIMEOUT )
        return END_LOST;
    if ( _endCause == ZNDNet::ZNDClient::END_REFUSED )
        return END_REFUSED;
    switch ( _endKick )
    {
    case 0:
    case kKickHostQuit: return END_HOST_LEFT;   // (0: a host that gives no reason closed its session)
    case kKickTimedOut: return END_TIMED_OUT;
    case kKickStarted:
    case kKickFull:
    case kKickData: return END_REFUSED;
    default: return _endKick >= kKickReleased ? END_RELEASED : END_REMOVED;
    }
}

uint8_t NC_STACK_windp::PeekKickReason()
{
    LatchEnd();
    return _kickReason;
}

bool NC_STACK_windp::HasLobby()
{
    if (!IsConnected())
        return false;
    
    return _hasLobby;
}

bool NC_STACK_windp::IsJoined()
{
    if (connType != 2)
        return false;
    
    return zcon->GetMySesID() != 0;
}


bool NC_STACK_windp::Host(const std::string &gameName, int playerNum)
{
    if (connType != 1)
        return false;
    
    // a co-op host also listens on IPv6 (the same port; src/netlib/zndNet.h SetIPv6), with this computer's IPv6 networks
    // as its home (a source there is a home source, as a private IPv4 address is)
    if ( (_joinCaps.shared || !_joinSecret.empty()) && !NoIPv6() )
    {
        std::vector<Local6::Addr> list;
        Local6::Addr sys;
        bool haveSys = false;
        std::string why;
        Local6::Gather(&list, &sys, &haveSys, &why);
        zhost->SetHomeNets6(Local6::HomeNets(list));
        zhost->SetIPv6(true);
    }
    if ( !zhost->Start(_myName, NetPort(), gameName, playerNum) )
        return false;
    s_host6Open = zhost->IPv6Open();
    zhost->SetReasonedTimeout(_joinCaps.shared);
    zhost->SetSmallRelay(_joinCaps.shared);
    _myID = zhost->GetMyID();
    printf("[MP-NET] hosting as '%s', addresses: %s\n", _joinIdent.c_str(), LogMask::List(LocalAddresses()).c_str());
    fflush(stdout);
    
    ReloadUsersList();
    return true;
}



bool NC_STACK_windp::HostSocketOpen() const
{
    return zhost && zhost->SocketOpen();
}

size_t NC_STACK_windp::EnumSessions(IDVPair *stak)
{
    //ask sessions
    printf("%s\n", __PRETTY_FUNCTION__);
    return 0;
}

size_t NC_STACK_windp::GetSessionName(windp_getNameMsg *sessName)
{
    if (sessName->id < _rawSessions.size())
    {
        sessName->name = _rawSessions.at(sessName->id).name;
        return 1;
    }
    return 0;
}

std::string NC_STACK_windp::GetCurrentSessionName()
{
    return _sesName;
}

size_t NC_STACK_windp::JoinSession(const std::string &sessName)
{
    //join session
    printf("%s\n", __PRETTY_FUNCTION__);
    return 0;
}

size_t NC_STACK_windp::CreateSession(windp_openSessionMsg *osm)
{
    //open session
    printf("%s\n", __PRETTY_FUNCTION__);
    return 0;
}

size_t NC_STACK_windp::GetSessionData(IDVPair *stak)
{
    //get session
    printf("%s\n", __PRETTY_FUNCTION__);
    return 0;
}

size_t NC_STACK_windp::CloseSession(IDVPair *stak)
{
    //close session
    if (connType == 1)
    {
        if (zhost && _joinCaps.shared)
            zhost->CloseSessionNow(kKickHostQuit);   // a co-op host leaving: every player is told now
        else if (zhost)
            zhost->CloseSession(0);
    }
    printf("%s\n", __PRETTY_FUNCTION__);
    return 0;
}

size_t NC_STACK_windp::GetSessionStatus()
{
    if (!zcon)
        return SESSION_STATUS_NONE;

    return SESSION_STATUS_NONE;
}

size_t NC_STACK_windp::SetSessionName(const char *sessName)
{
    // the host's advertised session name: a player joining later is told the current one (a shared station's name
    // carries the selected mission, src/net_shared.h)
    if ( !zhost || !sessName )
        return 0;
    zhost->SetSessionName(sessName);
    _sesName = sessName;
    return 1;
}

std::vector<uint64_t> NC_STACK_windp::FreshMemberIds()
{
    // straight from the network library, not the copy the event queue last refreshed (a join may still be queued)
    std::vector<uint64_t> ids;
    ZNDNet::UserInfoVect now;
    if ( zcon && zcon->GetUsers(now) )
        for ( const ZNDNet::UserInfo &u : now )
            ids.push_back(u.ID);
    return ids;
}

void NC_STACK_windp::KickIdNow(uint64_t id, uint8_t reason)
{
    if ( zhost && id && id != _myID )
        zhost->KickUserWhy(id, reason);   // synchronous: it is out of the session before the next send (the reason
                                          // goes on the disconnect packet, after its queued sends were cleared)
}

#ifdef UA_TEST_HOOKS
void NC_STACK_windp::TestDeafTo(uint64_t id)
{
    if ( connType == 1 && zhost )
        zhost->TestDeafTo(id);
}

void NC_STACK_windp::TestHostDeaf()
{
    if ( connType == 2 && zcli )
        zcli->TestDeaf();
}
#endif

static_assert(NC_STACK_windp::kKickHostQuit == ZNDNet::DISCONNECT_HOST_QUIT && NC_STACK_windp::kKickTimedOut == ZNDNet::DISCONNECT_TIMED_OUT,
              "the network library's reasons are the game's");

uint8_t NC_STACK_windp::TakeKickReason()
{
    LatchEnd();
    const uint8_t r = _kickReason;
    _kickReason = 0;
    return r;
}

size_t NC_STACK_windp::CreatePlayer(windp_createPlayerMsg *cp)
{
    //create player
    printf("%s\n", __PRETTY_FUNCTION__);
    return 0;
}

size_t NC_STACK_windp::DeletePlayer(const char *playerName)
{
    //destroy player
    printf("%s\n", __PRETTY_FUNCTION__);
    return 0;
}


bool NC_STACK_windp::GetPlayerData(uint32_t index, TDPPlayerData *out) const
{
    //get player data
    if (index >= _rawUsers.size())
        return 0;
    
    const ZNDNet::UserInfo &usr = _rawUsers.at(index);
    out->name = usr.name;
    out->flags = usr.ID == _myID ? TDPPlayerData::NPD_ITSME : 0;
    out->Index = index;
    return 1;
}

std::vector<TDPPlayerData> NC_STACK_windp::GetPlayersData() const
{
    std::vector<TDPPlayerData> tmp;
    tmp.resize( _rawUsers.size() );
    
    for(uint32_t i = 0; i < _rawUsers.size(); i++)
    {
        TDPPlayerData &p = tmp[i];
        const ZNDNet::UserInfo &usr = _rawUsers.at(i);
        p.Index = i;
        p.name = usr.name;
        p.flags = usr.ID == _myID ? TDPPlayerData::NPD_ITSME : 0;
    }
    return tmp;
}

int32_t NC_STACK_windp::GetMyIndex() const
{
    return _myIndex;
}

std::string NC_STACK_windp::GetPlayerName(uint32_t index) const
{
    if (index >= _rawUsers.size())
        return std::string();
    return _rawUsers.at(index).name;
}

int32_t NC_STACK_windp::GetPlayerIndex(const std::string &name) const
{
    for(uint32_t i = 0; i < _rawUsers.size(); i++)
    {
        if ( !StriCmp(_rawUsers[i].name, name) )
            return i;
    }
    return -1;
}

bool NC_STACK_windp::IsPlayer(const std::string &name) const
{
    for(const ZNDNet::UserInfo &p : _rawUsers)
    {
        if ( !StriCmp(p.name, name) )
            return true;
    }
    return false;
}


bool NC_STACK_windp::Broadcast(void *data, size_t dataSize, bool garantee)
{
    return QueueBroadcast(data, dataSize, garantee);
}

bool NC_STACK_windp::Send(void *data, size_t dataSize, const std::string &recvID, bool garantee)
{
    FlushBroadcastBuffer();
    
    return SendLowLevel(data, dataSize, recvID, garantee);
}

size_t NC_STACK_windp::QueueBroadcast(void *data, size_t dataSize, bool garantee)
{
    if (!zcon)
        return 0;
    
    if ( broadcastBuff_off + dataSize > broadcastBuff.size() )
        FlushBroadcastBuffer();

    if ( dataSize > broadcastBuff.size() )
        return BroadcastLowLevel(data, dataSize, garantee);

    std::memcpy( broadcastBuff.data() + broadcastBuff_off, data, dataSize );
    broadcastBuff_off += dataSize;

    return dataSize;
}

bool NC_STACK_windp::BroadcastAllows(uint64_t id) const
{
    for ( uint64_t x : _castAllow )
        if ( x == id )
            return true;
    return false;
}

size_t NC_STACK_windp::BroadcastLowLevel(void *data, size_t dataSize, bool garantee)
{
    if (!zcon)
        return 0;

    if ( _castAllowOn && zhost )
    {
        // a co-op host in a mission: to each active player by its id (checked again here, as the data leaves)
        for ( uint64_t id : FreshMemberIds() )
            if ( id && id != _myID && BroadcastAllows(id) )
                zcon->SendData(id, data, dataSize, (garantee ? ZNDNet::PKT_FLAG_GARANT : 0));
        _bytesOut += dataSize;
        _bytesCast += dataSize;
        _packetsOut++;
        return dataSize;
    }
    
    zcon->BroadcastData(data, dataSize, (garantee ? ZNDNet::PKT_FLAG_GARANT : 0));
    _bytesOut += dataSize;
    _bytesCast += dataSize;
    _packetsOut++;
    
    return dataSize;
}

size_t NC_STACK_windp::SendLowLevel(void *data, size_t dataSize, const std::string &recvID, bool garantee)
{
    if (!zcon)
        return 0;

    uint64_t id = GetUserID(recvID);
    if (!id)
        return 0;

    zcon->SendData(id, data, dataSize, (garantee ? ZNDNet::PKT_FLAG_GARANT : 0));
    _bytesOut += dataSize;
    _packetsOut++;
 
    return dataSize;
}

bool NC_STACK_windp::SendTo(uint64_t id, void *data, size_t dataSize, bool garantee)
{
    if ( !zcon || !id )
        return false;
    FlushBroadcastBuffer();   // in order with what was queued for everyone before it
    zcon->SendData(id, data, dataSize, (garantee ? ZNDNet::PKT_FLAG_GARANT : 0));
    _bytesOut += dataSize;
    _packetsOut++;
    return true;
}

uint64_t NC_STACK_windp::HostId() const
{
    if ( connType == 1 )
        return _myID;
    // the host's id as the session join itself named it (no user list needed); else the list's first entry
    if ( connType == 2 && zcli && zcli->HostID() )
        return zcli->HostID();
    if ( connType == 2 && !_rawUsers.empty() )
        return _rawUsers.front().ID;
    return 0;
}

void NC_STACK_windp::KickIdLater(uint64_t id, uint32_t delayMs, uint8_t reason)
{
    if ( !id )
        return;
    for (const auto &k : _pendingKicks)
        if ( k.id == id )
            return;
    _pendingKicks.push_back( {id, SDL_GetTicks() + delayMs, reason} );
}

std::string NC_STACK_windp::HostName() const
{
    if ( connType == 1 )
        return _myName;
    if ( connType == 2 && !_rawUsers.empty() )
        return _rawUsers.front().name;
    return std::string();
}

void NC_STACK_windp::KickLater(const std::string &name, uint32_t delayMs)
{
    // by connection id, not name: a new player who takes the same name later is not affected
    const uint64_t id = GetUserID(name);
    if ( !id )
        return;
    for (const auto &k : _pendingKicks)
        if ( k.id == id )
            return;
    _pendingKicks.push_back( {id, SDL_GetTicks() + delayMs, 0} );
}

bool NC_STACK_windp::KickPending(const std::string &name)
{
    const uint64_t id = GetUserID(name);
    for (const auto &k : _pendingKicks)
        if ( id && k.id == id )
            return true;
    return false;
}

void NC_STACK_windp::RunPendingKicks()
{
    if ( _pendingKicks.empty() || !zhost )
        return;
    const uint32_t now = SDL_GetTicks();
    for (size_t i = 0; i < _pendingKicks.size(); )
    {
        if ( (int32_t)(now - _pendingKicks[i].when) >= 0 )
        {
            if ( _pendingKicks[i].reason )
                zhost->KickUserWhy(_pendingKicks[i].id, _pendingKicks[i].reason);
            else
                zhost->KickUser(_pendingKicks[i].id);
            _pendingKicks.erase(_pendingKicks.begin() + i);
        }
        else
            i++;
    }
}

std::string NC_STACK_windp::LocalAddresses()
{
    IPaddress addrs[16];
    const int n = SDLNet_GetLocalAddresses(addrs, 16);
    std::string out;
    for (int i = 0; i < n; i++)
    {
        const uint8_t *b = (const uint8_t *)&addrs[i].host;   // network byte order
        if ( b[0] == 0 || b[0] == 127 || (b[0] == 169 && b[1] == 254) )
            continue;   // none, loopback, link-local
        const std::string a = fmt::sprintf("%d.%d.%d.%d", b[0], b[1], b[2], b[3]);
        if ( out.find(a) != std::string::npos )
            continue;
        if ( !out.empty() )
            out += ", ";
        out += a;
    }
    return out;
}

bool NC_STACK_windp::Recv(windp_recvMsg *recv)
{
    if (!zcon)
        return false;

    RunPendingKicks();

    // a join still waiting for its host (ConnectBegin): its events are ConnectStep's, none is taken here
    if ( _connPending )
        return false;

    ZNDNet::Event *evt = zcon->Events_Pop(); 
    
    if (!evt)
        return false;
    
    recv->msgType = RECVMSG_NONE;
    recv->senderId = 0;
    recv->leaveType = 0;
    
    bool continueRecv = true;
    
    switch( evt->type )
    {
        case ZNDNet::EVENT_SESSION_LIST:
        {
            if (zcli)
                zcli->GetSessions(_rawSessions);
        }
        break;
        
        case ZNDNet::EVENT_SESSION_JOIN:
        {
            ZNDNet::EventNameID *dat = (ZNDNet::EventNameID *)evt;
            _sesID = dat->id;
            _sesName = dat->name;
        }
        break;
        
        case ZNDNet::EVENT_USER_ADD:
        {
            ZNDNet::EventNameID *dat = (ZNDNet::EventNameID *)evt;
            zcon->GetUsers(_rawUsers);
            UpdateOwnPlayerIndex();
            
            recv->msgType = RECVMSG_CREATEPLAYER;
            recv->senderName = dat->name;
            recv->senderId = dat->id;
        }
        break;

        case ZNDNet::EVENT_USER_LEAVE:
        {
            ZNDNet::EventNameID *dat = (ZNDNet::EventNameID *)evt;
            zcon->GetUsers(_rawUsers); 
            UpdateOwnPlayerIndex();
            
            recv->msgType = RECVMSG_DESTROYPLAYER;
            recv->senderName = dat->name;
            recv->senderId = dat->id;   // kept even though the name is already gone from the player list
            recv->leaveType = dat->value;
        }
        break;
        
        case ZNDNet::EVENT_DATA:
        {
            ZNDNet::EventData *dat = (ZNDNet::EventData *)evt;
            // the sender's identity first: data from a player the copied list does not know yet (the list arrives
            // after the session join) makes the copy fresh before anything is dispatched
            if ( GetUserName(dat->from).empty() )
            {
                zcon->GetUsers(_rawUsers);
                UpdateOwnPlayerIndex();
            }
            
            recv->msgType = RECVMSG_NORMAL;
            recv->_data.assign(dat->data, dat->data + dat->size);
            recv->data = recv->_data.data();
            recv->size = recv->_data.size();
            recv->senderName = GetUserName(dat->from);
            recv->senderId = dat->from;
            recv->cast = dat->cast;
        }
        break;
        
        case ZNDNet::EVENT_USER_LIST:
        {
            zcon->GetUsers(_rawUsers);   
            UpdateOwnPlayerIndex();
        }
        break;

        case ZNDNet::EVENT_DISCONNECT:
        case ZNDNet::EVENT_CONNERR:
        {
            // why it ended was written before this event (src/netlib/client.h EndCause): taken, once, with whatever
            // the host said (the screens read that record, not this event)
            LatchEnd();
            zcon->Stop();
            continueRecv = false;
        }
        break;

        default:
            break;
    }
    delete evt;
    
    return continueRecv;
}

size_t NC_STACK_windp::FlushBroadcastBuffer()
{
    // flush buffer
    if (broadcastBuff_off == 0)
        return 0;
    
    size_t ret = BroadcastLowLevel(broadcastBuff.data(), broadcastBuff_off, true);

    if ( ret )
        broadcastBuff_off = 0;

    return ret;
}

size_t NC_STACK_windp::GetCaps(IDVPair *stak)
{
    // get caps info
    printf("%s\n", __PRETTY_FUNCTION__);
    return 0;
}

size_t NC_STACK_windp::LockSession(int *arg)
{
    // 1 = closed to new players (game started, or every station taken),
    // 0 = open again. Without this a player who joins after the start gets
    // game messages in the lobby and the game stops with an error.
    if (zhost && arg)
    {
        zhost->SetRefuseCode(*arg == LOCK_FULL ? ZNDNet::ERR_CONN_FULL : (*arg ? ZNDNet::ERR_CONN_CLOSED : 0));
        zhost->ShowSession(*arg == LOCK_OPEN);
        printf("[MP-NET] session %s to new players\n", *arg == LOCK_FULL ? "full, closed" : (*arg ? "closed" : "open"));
        fflush(stdout);
    }
    return 0;
}

size_t NC_STACK_windp::Reset(IDVPair *stak)
{
    _castAllow.clear();
    _castAllowOn = false;
    if (zcli)
    {
        zcli->SendDisconnect();
        zcli->Stop();
        LatchEnd();   // the final record, once the worker has ended (it outlives the connection)
        delete zcli;
    }
    else if (zhost)
    {
        // a co-op host leaving tells every player now (and closes admission first); ordinary versus as before
        if ( _joinCaps.shared )
            zhost->CloseSessionNow(kKickHostQuit);
        zhost->CloseSession(0);
        zhost->Stop();
        delete zhost;
    }
    
    zcon = NULL;
    zcli = NULL;
    zhost = NULL;
    s_host6Open = false;
    _pendingKicks.clear();
    _joinCaps.Reset();   // the co-op capability belongs to one transport attempt only
    _joinSecret.clear(); // ... and so does the join secret
    _joinSecretRule = ZNDNet::ZNDNet::SECRET_EVERYONE;
    // reset
    printf("%s\n", __PRETTY_FUNCTION__);
    return 0;
}

uint32_t NC_STACK_windp::GetPlayerCount() const
{
    return _rawUsers.size();
}

bool NC_STACK_windp::GetRemoteStart(windp_arg87 *arg)
{
    //check remote start
    arg->isClient = false;
    arg->isHoster = false;

    if (!zcon)
        return true;

    if (zcon == zhost)
    {
        arg->isHoster = true;
        return true;
    }

    if (zcon == zcli)
    {
        arg->isClient = true;
        return true;
    }

    return 1;
}

size_t NC_STACK_windp::GetLocalName(IDVPair *stak)
{
    //ask local machine
    printf("%s\n", __PRETTY_FUNCTION__);
    return 0;
}

void NC_STACK_windp::SetVersion(const std::string &ver)
{
    //set session ident
    version_ident = ver;
}

size_t NC_STACK_windp::GetProvType()
{
    // get provider type
    printf("%s\n", __PRETTY_FUNCTION__);
    return connType;
}

size_t NC_STACK_windp::GetStats(int *stak)
{
    // diagnos
    printf("%s\n", __PRETTY_FUNCTION__);
    return 0;
}


void NC_STACK_windp::ReloadUsersList()
{
    if (connType > 0 && zcon && SDL_GetTicks() > _nextUsersGet)
    {
        _nextUsersGet = SDL_GetTicks() + CONF_USERS_GET_TIME;
        zcon->GetUsers(_rawUsers);
        UpdateOwnPlayerIndex();
    }
}

void NC_STACK_windp::UpdateOwnPlayerIndex()
{
    for(_myIndex = 0; _myIndex < (int32_t)_rawUsers.size(); _myIndex++)
    {
        if (_rawUsers[_myIndex].ID == _myID)
            return;
    }
    
    _myIndex = -1;
}

void NC_STACK_windp::ReloadSessionsList()
{
    if (connType > 0 && zcli && SDL_GetTicks() > _nextSessionsGet)
    {
        _nextSessionsGet = SDL_GetTicks() + CONF_SESS_GET_TIME;
        zcli->GetSessions(_rawSessions);
    }
}


uint64_t NC_STACK_windp::GetUserID(const std::string &name)
{
    for(const ZNDNet::UserInfo& inf : _rawUsers)
        if (StriCmp(name, inf.name) == 0)   // the same case rule as the network library and the lobby
            return inf.ID;
    return 0;
}

std::string NC_STACK_windp::GetUserName(uint64_t id)
{
    for(const ZNDNet::UserInfo& inf : _rawUsers)
        if (inf.ID == id)
            return inf.name;
    return "";
}

















void UserData::yw_FractionInit()
{
    const TMapRegionInfo &lvl = p_YW->_globalMapRegions.MapRegions[ netLevelID ];

    FreeFraction = lvl.FractionsBits & ( World::OWNER_RESIST_BIT |   World::OWNER_GHOR_BIT
                                     |   World::OWNER_MYKO_BIT   |   World::OWNER_TAER_BIT );

    uint32_t frkt = 0;
    if ( FreeFraction & World::OWNER_RESIST_BIT )
    {
        frkt = World::OWNER_RESIST_BIT;
    }
    else if ( FreeFraction & World::OWNER_GHOR_BIT )
    {
        frkt =  World::OWNER_GHOR_BIT;
    }
    else if ( FreeFraction & World::OWNER_MYKO_BIT )
    {
        frkt = World::OWNER_MYKO_BIT;
    }
    else if ( FreeFraction & World::OWNER_TAER_BIT )
    {
        frkt = World::OWNER_TAER_BIT;
    }

    SelectedFraction = frkt;
    FreeFraction &= ~frkt;
}

void UserData::AfterMapChoose()
{
    if ( netSel < 0 )
        return;
    
    switch ( p_YW->_netDriver->GetMode() )
    {
        case 1:
        {
            // the level field says the mode too: "S<level>" for a shared station (src/net_shared.h)
            std::string bff = fmt::sprintf("%s%s%s%s%s", NetShared::LevelField(netLevelID, g_netShared.Host()), "|", p_YW->_netDriver->GetMyName(), "|", p_YW->_buildDate);
            // the transport admits at most as many players as the map has stations, in one place (atomic); a shared
            // station: its four seats (the host and three guests, src/net_seats.h; a fifth is refused as full here)
            const int places = g_netShared.Host() ? NetSeats::kSeats : std::max(2, std::min(4, (int)p_YW->_globalMapRegions.MapRegions[ netLevelID ].RoboCount));
            if ( !p_YW->_netDriver->Host(bff, places) )
            {
                fmt::printf("Could not start the host on UDP port %d\n", (int)NetPort());
                return;
            }
            
            p_YW->_isNetGame = true;
            netSel = -1;
            netSelMode = NETSCREEN_INSESSION;
            netName = "";
            netNameCurPos = 0;
            network_listvw.firstShownEntries = 0;
            network_listvw.selectedEntry = 0;

            lobbyPlayers[ 0 ].Name = p_YW->_netDriver->GetMyName();

            yw_FractionInit();

            rdyStart = true;
            lobbyPlayers[0].Ready = true;

            // where the others join: this computer's addresses, first line of the lobby messages
            const std::string addrs = NC_STACK_windp::LocalAddresses();
            if ( !CoopPage::Versus::Active() && !addrs.empty() )
                sub_4D0C24(p_YW, Locale::Text::Advanced(Locale::ADV_COMPUTER),
                           fmt::sprintf(Locale::Text::Advanced(Locale::ADV_NET_HOST_ADDRESS), addrs));
        }
        break;
            
        case 2:
            
            break;
        
        default:
            break;
    }
    return;

    if ( p_YW->_netDriver->GetSessionStatus() )
    {
        TMapRegionInfo &lvl = p_YW->_globalMapRegions.MapRegions[ netLevelID ];

        int numpl = p_YW->_netDriver->GetPlayerCount();

        netSelMode = NETSCREEN_INSESSION;
        netName = "";
        netNameCurPos = 0;
        network_listvw.firstShownEntries = 0;
        network_listvw.selectedEntry = 0;
        netSel = -1;

        bool selected = false;
        int plid = 0;

        if ( lvl.IsFraction(World::OWNER_RESIST) )
        {
            SelectedFraction = World::OWNER_RESIST_BIT;
            FreeFraction &= ~World::OWNER_RESIST_BIT;
            lobbyPlayers[ plid ].NetFraction = World::OWNER_RESIST_BIT;
            numpl--;
            plid++;
            selected = true;
        }
        else
        {
            FreeFraction &= ~World::OWNER_RESIST_BIT;
        }

        if ( lvl.IsFraction(World::OWNER_GHOR) )
        {
            if (numpl > 0)
            {
                numpl--;
                FreeFraction &= ~World::OWNER_GHOR_BIT;
                lobbyPlayers[ plid ].NetFraction = World::OWNER_GHOR_BIT;
                plid++;
                if (!selected)
                {
                    selected = true;
                    SelectedFraction = World::OWNER_GHOR_BIT;
                }
            }
        }
        else
        {
            FreeFraction &= ~World::OWNER_GHOR_BIT;
        }

        if ( lvl.IsFraction(World::OWNER_MYKO) )
        {
            if (numpl > 0)
            {
                numpl--;
                FreeFraction &= ~World::OWNER_MYKO_BIT;
                lobbyPlayers[ plid ].NetFraction = World::OWNER_MYKO_BIT;
                plid++;
                if (!selected)
                {
                    selected = true;
                    SelectedFraction = World::OWNER_MYKO_BIT;
                }
            }
        }
        else
        {
            FreeFraction &= ~World::OWNER_MYKO_BIT;
        }

        if ( lvl.IsFraction(World::OWNER_TAER) )
        {
            if (numpl > 0)
            {
                numpl--;
                FreeFraction &= ~World::OWNER_TAER_BIT;
                lobbyPlayers[ plid ].NetFraction = World::OWNER_TAER_BIT;
                plid++;
                if (!selected)
                {
                    selected = true;
                    SelectedFraction = World::OWNER_TAER_BIT;
                }
            }
        }
        else
        {
            FreeFraction &= ~World::OWNER_TAER_BIT;
        }

        for(TNetPlayerLobbyData &pl : lobbyPlayers)
            pl.DataChecksum = 0;

        uamessage_setLevel msg_slvl;
        msg_slvl.lvlID = netLevelID;
        msg_slvl.msgID = UAMSG_SETLEVEL;
        msg_slvl.owner = 0;

        p_YW->NetBroadcastMessage(&msg_slvl, sizeof(msg_slvl), true);

        p_YW->SendCRC(netLevelID);

        p_YW->_netDriver->FlushBroadcastBuffer();

        // the level field says the mode too: "S<level>" for a shared station (src/net_shared.h)
        std::string bff = fmt::sprintf("%s%s%s%s%s", NetShared::LevelField(netLevelID, g_netShared.Host()), "|", netPlayerName, "|", p_YW->_buildDate);

        p_YW->_netDriver->SetSessionName(bff.c_str());
    }
    else if ( remoteMode )
    {
        TMapRegionInfo &lvl = p_YW->_globalMapRegions.MapRegions[ netLevelID ];

        int numpl = p_YW->_netDriver->GetPlayerCount();

        netSelMode = NETSCREEN_INSESSION;
        netName = "";
        netNameCurPos = 0;
        network_listvw.firstShownEntries = 0;
        network_listvw.selectedEntry = 0;
        netSel = -1;

        bool selected = false;
        int plid = 0;

        if ( lvl.IsFraction(World::OWNER_RESIST) )
        {
            SelectedFraction = World::OWNER_RESIST_BIT;
            FreeFraction &= ~World::OWNER_RESIST_BIT;
            lobbyPlayers[ plid ].NetFraction = World::OWNER_RESIST_BIT;
            numpl--;
            plid++;
            selected = true;
        }
        else
        {
            FreeFraction &= ~World::OWNER_RESIST_BIT;
        }

        if ( lvl.IsFraction(World::OWNER_GHOR) )
        {
            if (numpl > 0)
            {
                numpl--;
                FreeFraction &= ~World::OWNER_GHOR_BIT;
                lobbyPlayers[ plid ].NetFraction = World::OWNER_GHOR_BIT;
                plid++;
                if (!selected)
                {
                    selected = true;
                    SelectedFraction = World::OWNER_GHOR_BIT;
                }
            }
        }
        else
        {
            FreeFraction &= ~World::OWNER_GHOR_BIT;
        }

        if ( lvl.IsFraction(World::OWNER_MYKO) )
        {
            if (numpl > 0)
            {
                numpl--;
                FreeFraction &= ~World::OWNER_MYKO_BIT;
                lobbyPlayers[ plid ].NetFraction = World::OWNER_MYKO_BIT;
                plid++;
                if (!selected)
                {
                    selected = true;
                    SelectedFraction = World::OWNER_MYKO_BIT;
                }
            }
        }
        else
        {
            FreeFraction &= ~World::OWNER_MYKO_BIT;
        }

        if ( lvl.IsFraction(World::OWNER_TAER) )
        {
            if (numpl > 0)
            {
                numpl--;
                FreeFraction &= ~World::OWNER_TAER_BIT;
                lobbyPlayers[ plid ].NetFraction = World::OWNER_TAER_BIT;
                plid++;
                if (!selected)
                {
                    selected = true;
                    SelectedFraction = World::OWNER_TAER_BIT;
                }
            }
        }
        else
        {
            FreeFraction &= ~World::OWNER_TAER_BIT;
        }

        uamessage_lobbyInit limsg;
        limsg.lvlID = netLevelID;
        limsg.msgID = UAMSG_LOBBYINIT;
        limsg.owner = 0;

        p_YW->NetBroadcastMessage(&limsg, sizeof(limsg), true);

        p_YW->_netDriver->FlushBroadcastBuffer();
    }
    else
    {
        if (isHost)
        {
            // the level field says the mode too: "S<level>" for a shared station (src/net_shared.h)
        std::string bff = fmt::sprintf("%s%s%s%s%s", NetShared::LevelField(netLevelID, g_netShared.Host()), "|", netPlayerName, "|", p_YW->_buildDate);

            if (p_YW->_netDriver->GetProvType() == 4) //MODEM!!!!
                GFX::Engine.windd_func320(NULL);

            windp_openSessionMsg os;
            os.name = bff.c_str();
            os.maxplayers = 4;

            size_t res = p_YW->_netDriver->CreateSession(&os);

            if (p_YW->_netDriver->GetProvType() == 4) //MODEM!!!!
                GFX::Engine.windd_func321(NULL);

            if ( !res )
                return;
        }

        windp_createPlayerMsg cp;
        cp.name = netPlayerName.c_str();
        cp.flags = 1;

        if (p_YW->_netDriver->CreatePlayer(&cp))
        {
            p_YW->_isNetGame = true;
            netSel = -1;
            netSelMode = NETSCREEN_INSESSION;
            netName = "";
            netNameCurPos = 0;
            network_listvw.firstShownEntries = 0;
            network_listvw.selectedEntry = 0;

            int plid = p_YW->_netDriver->GetPlayerCount();

            lobbyPlayers[ plid - 1 ].Name = cp.name;

            yw_FractionInit();

            rdyStart = true;
            lobbyPlayers[ plid - 1].Ready = true;
        }
    }
}

void UserData::yw_NetOKProvider()
{
    const bool codes = CoopPage::Versus::Available();
    const bool host = netSel == 0 || netSel == 2;
    if ( netSel >= 0 && netSel < (codes ? 4 : 2) )
    {
        GFX::Engine.windd_func320(NULL);

        if ( p_YW->_netDriver->SetMode(host) )
        {
            if ( codes && netSel < 2 && !CoopPage::Versus::Select(p_YW, host) )
            {
                p_YW->_netDriver->Reset(nullptr);
                GFX::Engine.windd_func321(NULL);
                return;
            }
            netSelMode = NETSCREEN_ENTER_NAME;
            netSel = -1;
            network_listvw.firstShownEntries = 0;
            network_listvw.selectedEntry = 0;

            p_YW->GuiWinClose( &network_listvw );

            netName = netPlayerName;

            netNameCurPos = netName.size();
        }

        GFX::Engine.windd_func321(NULL);

        update_time_norm = 200;
        flush_time_norm = 200;
    }
}

void UserData::yw_JoinNetGame()
{
    if ( p_YW->_netDriver->GetProvType() != 4 || modemAskSession )
    {
        windp_getNameMsg gName;
        gName.id = netSel;

        if ( p_YW->_netDriver->GetSessionName(&gName) )
        {
            if ( p_YW->_netDriver->GetProvType() == 4 )
                GFX::Engine.windd_func320(NULL);

            if ( p_YW->_netDriver->JoinSession(gName.name) )
            {
                if ( p_YW->_netDriver->GetProvType() == 4 )
                    GFX::Engine.windd_func321(NULL);

                netName = "";
                netNameCurPos = 0;
                netLevelID = 0;

                std::string buf = gName.name;

                for (size_t i = 0; i < buf.length(); i++)
                {
                    if (buf[i] == '"')
                    {
                        buf.resize(i);

                        netLevelID = atoi(buf.c_str());
                        break;
                    }
                }
                network_listvw.firstShownEntries = 0;
                netLevelName = p_YW->GetLevelName(netLevelID);

                for(TDPPlayerData &p : p_YW->_netDriver->GetPlayersData())
                {

                    if ( p.Index >= lobbyPlayers.size() )

                        continue;   // the lobby has four places
                    lobbyPlayers[p.Index].Name = p.name;
                    
                    if (p.IsItMe())
                    {
                        lobbyPlayers[p.Index].Name += "X";
                    }
                }

                windp_createPlayerMsg crPlayerMsg;
                crPlayerMsg.name = netPlayerName.c_str();
                crPlayerMsg.flags = 1;

                if ( p_YW->_netDriver->CreatePlayer(&crPlayerMsg) )
                {
                    p_YW->_isNetGame = true;
                    netSel = -1;
                    netSelMode = NETSCREEN_INSESSION;
                    netName = "";
                    netNameCurPos = 0;
                    network_listvw.firstShownEntries = 0;
                    network_listvw.selectedEntry = 0;
                    isHost = false;

                    yw_FractionInit();
                }

                rdyStart = false;
                int32_t myIndex = p_YW->_netDriver->GetMyIndex();
                if (myIndex != -1)
                    lobbyPlayers[myIndex].Ready = false;

                p_YW->SendCRC(netLevelID);
            }
            else
            {
                if ( p_YW->_netDriver->GetProvType() == 4 )
                    GFX::Engine.windd_func320(NULL);

                //sb_0x46bb54__sub0(p_ypaworld, get_lang_string(p_ypaworld->string_pointers_p2, 2400, "YPA ERROR MESSAGE"), get_lang_string(p_ypaworld->string_pointers_p2, 2401, "SESSION NOT LONGER AVAILABLE"));
                fmt::printf("%s: %s\n", Locale::Text::Advanced(Locale::ADV_ERRHEAD), Locale::Text::Advanced(Locale::ADV_ERRNOSESS));

                if ( p_YW->_netDriver->GetProvType() == 4 )
                {
                    netSel = -1;
                    ExitFromNetworkToMain();
                }
                else
                {
                    p_YW->_netDriver->EnumSessions(NULL);
                }
            }
        }
    }
    else
    {
        if ( p_YW->_netDriver->GetProvType() == 4 )
            GFX::Engine.windd_func320(NULL);

        if ( p_YW->_netDriver->EnumSessions(NULL) )
        {
            modemAskSession = true;
        }

        if ( p_YW->_netDriver->GetProvType() == 4 )
            GFX::Engine.windd_func321(NULL);
    }
}

#ifdef UA_TEST_HOOKS
int g_netTestCrcDelay = 0;   // UA_TEST_NET_CRC_DELAY: menu frames until the held-back data checksum is sent
#endif

void UserData::JoinLobbyLessGame()
{
    if (p_YW->_netDriver->IsConnected())
    {
        uint32_t waitForSession = SDL_GetTicks() + 1000;
        while (SDL_GetTicks() < waitForSession && !p_YW->_netDriver->IsJoined())
            SDL_Delay(10);
        
        if (p_YW->_netDriver->IsJoined())
        {
            netName = "";
            netNameCurPos = 0;
            netLevelID = 0;

            std::string buf = p_YW->_netDriver->GetCurrentSessionName();
            printf("%s\n", buf.c_str());

            // the host's session name starts with the level id ("S<id>" for a shared station, src/net_shared.h);
            // anything else is no level
            {
                int lv = 0;
                bool shared = false;
                NetShared::ParseLevelField(buf, &lv, &shared);
                netLevelID = lv;
                yw_NetSharedSetSession(p_YW, false, shared ? lv : 0);
            }
            network_listvw.firstShownEntries = 0;
            netLevelName = p_YW->GetLevelName(netLevelID);

            for(TDPPlayerData &p : p_YW->_netDriver->GetPlayersData())
            {

                if ( p.Index >= lobbyPlayers.size() )

                    continue;   // the lobby has four places
                lobbyPlayers[p.Index].Name = p.name;

                if (p.IsItMe())
                {
                    lobbyPlayers[p.Index].Name += "X";
                }
            }
                
            p_YW->_isNetGame = true;

            // the host compares level and rules data before the start (it refuses a player whose data differ);
            // on this join path the checksum was never sent, so neither side could tell
#ifdef UA_TEST_HOOKS
            // UA_TEST_NET_CRC_DELAY=<frames>: this game's data checksum goes out that many menu frames later
            if ( const char *dl = getenv("UA_TEST_NET_CRC_DELAY") )
            {
                g_netTestCrcDelay = std::max(1, atoi(dl));
                printf("[NET-TEST] data checksum held back for %d frames\n", g_netTestCrcDelay);
            }
            else
#endif
            if ( netLevelID > 0 && netLevelID < 256 )
                p_YW->SendCRC(netLevelID);

            // a shared station's guest does not judge its installed data by the session's advertised mission: the host
            // tells this newcomer the current selection first (src/coop_control.cpp Connected) and its data check for
            // exactly that mission decides (a missing mission is refused by the host with its reason)
            if ( g_netShared.Guest() && g_netShared.levelMissing )
                printf("[SHARED] the advertised mission %d is not on this computer: waiting for the host's current one\n", netLevelID);

            netSel = -1;
            netSelMode = NETSCREEN_INSESSION;
            netName = "";
            netNameCurPos = 0;
            network_listvw.firstShownEntries = 0;
            network_listvw.selectedEntry = 0;
            p_YW->GuiWinOpen( &network_listvw );
            isHost = false;

            yw_FractionInit();
        }
    }
    return;
    
    if ( p_YW->_netDriver->GetProvType() != 4 || modemAskSession )
    {
        windp_getNameMsg gName;
        gName.id = netSel;

        if ( p_YW->_netDriver->GetSessionName(&gName) )
        {
            if ( p_YW->_netDriver->GetProvType() == 4 )
                GFX::Engine.windd_func320(NULL);

            if ( p_YW->_netDriver->JoinSession(gName.name) )
            {
                if ( p_YW->_netDriver->GetProvType() == 4 )
                    GFX::Engine.windd_func321(NULL);

                netName = "";
                netNameCurPos = 0;
                netLevelID = 0;

                std::string buf = gName.name;

                for (size_t i = 0; i < buf.length(); i++)
                {
                    if (buf[i] == '"')
                    {
                        buf.resize(i);

                        netLevelID = atoi(buf.c_str());
                        break;
                    }
                }
                network_listvw.firstShownEntries = 0;
                netLevelName = p_YW->GetLevelName(netLevelID);

                for(TDPPlayerData &p : p_YW->_netDriver->GetPlayersData())
                {

                    if ( p.Index >= lobbyPlayers.size() )

                        continue;   // the lobby has four places
                    lobbyPlayers[p.Index].Name = p.name;
                    
                    if (p.IsItMe())
                    {
                        lobbyPlayers[p.Index].Name += "X";
                    }
                }

                windp_createPlayerMsg crPlayerMsg;
                crPlayerMsg.name = netPlayerName.c_str();
                crPlayerMsg.flags = 1;

                if ( p_YW->_netDriver->CreatePlayer(&crPlayerMsg) )
                {
                    p_YW->_isNetGame = true;
                    netSel = -1;
                    netSelMode = NETSCREEN_INSESSION;
                    netName = "";
                    netNameCurPos = 0;
                    network_listvw.firstShownEntries = 0;
                    network_listvw.selectedEntry = 0;
                    isHost = false;

                    yw_FractionInit();
                }

                rdyStart = false;
                int32_t myIndex = p_YW->_netDriver->GetMyIndex();
                if (myIndex != -1)
                    lobbyPlayers[myIndex].Ready = false;

                p_YW->SendCRC(netLevelID);
            }
            else
            {
                if ( p_YW->_netDriver->GetProvType() == 4 )
                    GFX::Engine.windd_func320(NULL);

                //sb_0x46bb54__sub0(p_ypaworld, get_lang_string(p_ypaworld->string_pointers_p2, 2400, "YPA ERROR MESSAGE"), get_lang_string(p_ypaworld->string_pointers_p2, 2401, "SESSION NOT LONGER AVAILABLE"));
                fmt::printf("%s: %s\n", Locale::Text::Advanced(Locale::ADV_ERRHEAD), Locale::Text::Advanced(Locale::ADV_ERRNOSESS));

                if ( p_YW->_netDriver->GetProvType() == 4 )
                {
                    netSel = -1;
                    ExitFromNetworkToMain();
                }
                else
                {
                    p_YW->_netDriver->EnumSessions(NULL);
                }
            }
        }
    }
    else
    {
        if ( p_YW->_netDriver->GetProvType() == 4 )
            GFX::Engine.windd_func320(NULL);

        if ( p_YW->_netDriver->EnumSessions(NULL) )
        {
            modemAskSession = true;
        }

        if ( p_YW->_netDriver->GetProvType() == 4 )
            GFX::Engine.windd_func321(NULL);
    }
}

int yw_DestroyPlayer(NC_STACK_ypaworld *yw, const char *playerName)
{
    int32_t plID = yw->_netDriver->GetPlayerIndex(playerName);
    UserData *usr = yw->_GameShell;

    if ( plID != -1 )
    {
        for (size_t i = plID; i < usr->lobbyPlayers.size() - 1; i++ )
            usr->lobbyPlayers[ i ] = usr->lobbyPlayers[ i + 1 ];
    }

    return yw->_netDriver->DeletePlayer(playerName);
}

void UserData::yw_netcleanup()
{
    CoopPage::Versus::Stop();
    p_YW->_netDriver->FlushBroadcastBuffer();

    if( netSelMode ==NETSCREEN_INSESSION || p_YW->_isNetGameStarted )
        yw_DestroyPlayer( p_YW, netPlayerName.c_str() );

    if( ( netSelMode == NETSCREEN_INSESSION && isHost) || p_YW->_isNetGameStarted )
        p_YW->_netDriver->CloseSession(NULL);

    p_YW->_netDriver->Reset(NULL);

    netSelMode = NETSCREEN_MODE_SELECT;

    p_YW->_isNetGame = false;

    network_listvw.firstShownEntries = 0;
    netSel = -1;
    nInputMode = 0;
    isHost = false;
    blocked = false;
    netPlayerOwner = 0;
    netLevelID = 0;
    modemAskSession = false;
    sentAQ = false;

    for (TNetPlayerLobbyData &pl : lobbyPlayers)
        pl = UserData::TNetPlayerLobbyData();

    for (TNetPlayerData &pl : netPlayers)
        pl.Name.clear();

    rdyStart = false;

    p_YW->_isNetGameStarted = false;

    msgBuffers.clear();
    lastSender.clear();
    disconnected = false;
    problemTimer = 0;
    netProblem = 0;
    netProblemCountDown = 0;
    takTime = 0;
    noSent = false;
    FreeFraction = (World::OWNER_GHOR_BIT | World::OWNER_MYKO_BIT | World::OWNER_TAER_BIT);
    SelectedFraction = World::OWNER_RESIST_BIT;
    remoteMode = false;
    g_netShared.Reset();   // a shared station's session ends with the session

    log_netlog("netcleanup:      ende\n");
}

void UserData::ExitFromNetworkToMain()
{
    EnvMode = ENVMODE_TITLE;

    network_button->HideScreen();

    titel_button->ShowScreen();

    p_YW->GuiWinClose(&network_listvw);

    NC_STACK_button::button_66arg arg66;
    arg66.butID = UIWidgets::MAIN_MENU_WIDGET_IDS::BTN_MULTIPLAYER;
    arg66.field_4 = 2;

    sub_bar_button->SetState(&arg66);

    arg66.butID = 1219;
    arg66.field_4 = 2;
    sub_bar_button->SetState(&arg66);

    yw_netcleanup();
}

bool yw_initNetLogFile()
{
    dprintf("MAKE ME %s (multiplayer)\n", "yw_initNetLogFile");
    return true;
}

void UserData::yw_NetPrintStartInfo()
{
    if ( yw_initNetLogFile() )
    {
        log_netlog("-------------- Start YPA network session ------------------\n\n");

        size_t pT = p_YW->_netDriver->GetProvType();

        if ( pT == 1 )
            log_netlog("Provider: Hosting\n");
        else if ( pT == 2 )
            log_netlog("Provider: Connect\n");
        else
            log_netlog("!!! Unknown provider\n");

        log_netlog("for this povider I send a dplay-msg after %d ms\n", flush_time_norm);
        log_netlog("Following players startet with the game:\n");

        for(uint32_t i = 0; i < p_YW->_netDriver->GetPlayerCount(); i++)
        {
            int id;
            if ( (int32_t)i == p_YW->_netDriver->GetMyIndex() )
            {
                id = SelectedFraction;
            }
            else
            {
                id = lobbyPlayers[i].NetFraction;
            }
            
            std::string name = p_YW->_netDriver->GetPlayerName(i);

            switch ( id )
            {
            case World::OWNER_RESIST_BIT:
                log_netlog("    %s and plays Resistance\n", name.c_str());
                break;

            case World::OWNER_MYKO_BIT:
                log_netlog("    %s and plays Mykonier\n", name.c_str());
                break;

            case World::OWNER_TAER_BIT:
                log_netlog("    %s and plays Taerkasten\n", name.c_str());
                break;

            case World::OWNER_GHOR_BIT:
                log_netlog("    %s and plays Ghorkov\n", name.c_str());
                break;

            default:
                log_netlog("    %s and plays an unknown race\n", name.c_str());
                break;
            }
        }

        if ( isHost )
            log_netlog("\nThe local player is %s and is HOST\n", netPlayerName.c_str());
        else
            log_netlog("\nThe local player is %s and is CLIENT\n", netPlayerName.c_str());

        std::string tmp = p_YW->GetLevelName(netLevelID);
        log_netlog("They play level %d, this is %s\n", netLevelID, tmp.c_str());
        log_netlog("the session started at timeindex %d\n", p_YW->_timeStamp / 1000);
        log_netlog("\n\n--------------------------------------------------------\n");
    }
    else
    {
        ypa_log_out("Unable to open Network log script\n");
    }
}


void UserData::ypaworld_func151__sub7()
{
//  p_ypaworld->windp->windp_func91(v2);
    log_netlog("---------------- YPA Network Statistics -------------------\n\n");
    log_netlog("Sending:\n");
//  log_netlog("   bytes per second: %d\n", field_5487);
//  log_netlog("   bps minimum:      %d\n", field_547F);
//  log_netlog("   bps maximum:      %d\n", field_5483);
//  log_netlog("   packet size:      %d\n", field_549F);
//  log_netlog("   packet minimum:   %d\n", field_5493);
//  log_netlog("   packet maximum:   %d\n", field_5497);
    log_netlog("receiving:\n");
//  log_netlog("   bytes per second: %d\n", field_547B);
//  log_netlog("   bps minimum:      %d\n", field_5473);
//  log_netlog("   bps maximum:      %d\n", field_5477);
    log_netlog("statistical sr-thread info\n");
//  log_netlog("   max. in send list %d\n", v2[3]);
//  log_netlog("   max. in recv list %d\n", v2[2]);
    log_netlog("\nthe session ended at timeindex %d\n", p_YW->_timeStamp / 1000);
    log_netlog("-----------------------------------------------------------\n");

    dprintf("MAKE ME %s (multiplayer)\n", "ypaworld_func151__sub7");
}




//////////////multiplayer wnd///////////
netgamelst netgame_wnd;

void sb_0x451034__sub6(NC_STACK_ypaworld *yw)
{
    netgame_wnd.flags = 0x138;
    netgame_wnd.x = 0;
    netgame_wnd.y = 2 * yw->_screenSize.y / 3;
    netgame_wnd.w = yw->_screenSize.x - 1;
    netgame_wnd.h = 2 * yw->_fontH + 2;

    netgame_wnd.buttons.resize(2);
    netgame_wnd.buttons[0] = ButtonBox(yw->_guiTiles[0]->map[97].w, 0,
                                       yw->_guiTiles[0]->map[97].w, yw->_fontH);
    netgame_wnd.buttons[1] = ButtonBox(0, 0,
                                       yw->_guiTiles[0]->map[97].w, yw->_fontH);

    netgame_wnd.field_1CC = yw->_guiTiles[0]->map[97].w;
    netgame_wnd.field_1D0 = 2 * yw->_fontH;
    netgame_wnd.field_1D4 = yw->_screenSize.x;
    netgame_wnd.field_1D8 = netgame_wnd.field_1D0;
    netgame_wnd.field_1DC[0] = 0;
    netgame_wnd.field_21C = 0;

    netgame_wnd.cmdCommands.reserve(1024);

}

//netgui update
void ypaworld_func64__sub7__sub5(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    dprintf("MAKE ME %s (multiplayer)\n", "ypaworld_func64__sub7__sub5");
}
