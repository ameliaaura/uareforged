#include <cctype>
#include <cstdlib>
#include <algorithm>
#include <climits>
#include "zndNet.h"

namespace ZNDNet
{

// names are compared without regard to case everywhere (the user list and the game do so too)
static bool SameName(const std::string &a, const std::string &b)
{
    if ( a.size() != b.size() )
        return false;
    for (size_t i = 0; i < a.size(); i++)
        if ( tolower((unsigned char)a[i]) != tolower((unsigned char)b[i]) )
            return false;
    return true;
}
ZNDSingle::ZNDSingle(const std::string &servstring)
: ZNDNet(servstring), users(ZNDNET_SES_USERS_MAX)
{
    eStatus = 0;
    knownMutex = SDL_CreateMutex();
    refusedMutex = SDL_CreateMutex();
}

ZNDSingle::~ZNDSingle()
{
    Stop();
    SDL_DestroyMutex(knownMutex);
    SDL_DestroyMutex(refusedMutex);
}

bool ZNDSingle::TakeVersionRefusal(std::string *name, std::string *ident)
{
    bool got = false;
    if ( SDL_LockMutex(refusedMutex) == 0 )
    {
        got = refusedNew;
        if ( got )
        {
            *name = refusedName;
            *ident = refusedIdent;
            refusedNew = false;
        }
        SDL_UnlockMutex(refusedMutex);
    }
    return got;
}


bool ZNDSingle::Start(const std::string &name, uint16_t port, const std::string &sname, uint32_t max_players)
{
    sock = SDLNet_UDP_Open(port);
    if ( !sock )
        return false;
    // answers leave from the local address each peer's packets came to (several addresses: src/netlib/udppin.h)
    if ( SDL_LockMutex(pinMutex) == 0 )
    {
        pins.Clear();
        SDL_UnlockMutex(pinMutex);
    }
    bool pinned = false;
#ifdef UA_TEST_HOOKS
    // test builds: UA_TEST_NO_PIN=1: answers leave from the address the system chooses (as before this table)
    if ( !getenv("UA_TEST_NO_PIN") )
#endif
        pinned = sockIo.Attach(sock);
    printf("[MP-NET] host: %s\n", pinned ? "answers leave from the local address each player's packets came to"
                                         : "answers leave from the address the system chooses (no local address per packet here)");
    // IPv6 beside IPv4 on the same port (src/netlib/udpio.h UdpIo6); none: IPv4 alone, as before
    if ( wantIPv6 )
    {
        const bool six = sock6.Open(port);
        printf("[MP-NET] host: IPv6 %s\n", six ? "on (the same port)" : "off: no IPv6 socket on this computer");
#ifdef UA_TEST_HOOKS
        // test builds: UA_TEST_V6_DEAF=1: nothing that comes in over IPv6 is taken (an IPv6 firewall that drops it)
        if ( six && getenv("UA_TEST_V6_DEAF") )
        {
            testV6Deaf = true;
            printf("[MP-NET] host: test: nothing that comes in over IPv6 is taken\n");
        }
#endif
    }
    fflush(stdout);

    Setup(name, sname, max_players);

    return StartThreads(_RecvThread, _SendThread, _UpdateThread);
}

void ZNDSingle::Setup(const std::string &name, const std::string &sname, uint32_t max_players)
{
    mode = MODE_SINGLE;

    users.Init();
    cookieKey.NewKey();
    for (UsedCookie &u : usedCookies)
        u = UsedCookie();
    usedNext = 0;

    ME.net = true;
    ME.ID = GenerateID();
    ME.name = name;
    Secure::CleanName(ME.name, ZNDNET_USER_NAME_MAX);   // as every guest shows it (src/netlib/client.cpp)
    ME.status = NetUser::STATUS_CONNECTED;

    session.Init(GenerateID(), sname, false);
    session.max_players = max_players;
    session.open = true;

    session.users.push_back(&ME);
    session.lead = &ME;

    eStatus = 0;
    threadsEnd = false;
    PublishKnown();
}

void ZNDSingle::PublishKnown()
{
    std::vector<NetAddr> now;
    for (NetUserList::iterator it = users.begin(); it != users.end(); it++)
        now.push_back((*it)->addr);
    if (SDL_LockMutex(knownMutex) == 0)
    {
        known.swap(now);
        SDL_UnlockMutex(knownMutex);
    }
}

bool ZNDSingle::PreJoinShape(const uint8_t *data, size_t len)
{
    // flags, type; then the join fields (ParseJoin): a size byte each for the game's string and the name, both at least
    // one byte, and an identity of at most 255 after them; an echo has its salt, cookie and secret (kJoinSecretMax at
    // most) before them
    enum : size_t { kHandshakeMin = 2 + 2 + 1 + 1, kHandshakeMax = 2 + 2 + 255 + 255 + 1 + 255, kEcho = 4 + 8 + 1 };
    if ( !data || len < 2 || data[0] != PKT_FLAG_SYSTEM )
        return false;
    switch ( data[1] )
    {
    case SYS_MSG_HANDSHAKE: return len >= kHandshakeMin && len <= kHandshakeMax;
    case SYS_MSG_JOIN: return len >= kHandshakeMin + kEcho && len <= kHandshakeMax + kEcho + kJoinSecretMax;
    case SYS_MSG_DISCONNECT: return len == 2 + 16;   // a reasoned disconnect's receipt (ProcessSystemPkt)
    default: return false;
    }
}

bool ZNDSingle::PreJoinReply()
{
    if ( prejoinReplies.Allow(ttime.GetTicks(), ZNDNET_PREJOIN_REPLY_PER_SEC, ZNDNET_PREJOIN_REPLY_BURST) )
        return true;
    prejoinHeld++;
    if ( prejoinHeld == 1 || prejoinHeld % 1000 == 0 )
    {
        printf("[MP-NET] host: answers to joins held back, too many at once (%u so far)\n", (unsigned)prejoinHeld);
        fflush(stdout);
    }
    return false;
}

void ZNDSingle::RecvTake(const UDPpacket *p, const NetAddr &from, const NetAddr &local)
{
    // nothing is copied or queued for a sender the host does not know, beyond a few join packets
    if ( !RecvFilter(from, p->data, p->len, ttime.GetTicks()) )
        return;
    InRawPkt *pkt = new InRawPkt(p, from);
    pkt->local = local;
    Recv_PushInRaw(pkt);
}

void ZNDSingle::RecvTake6(const UDPpacket *p, const NetAddr &from, const NetAddr &local)
{
    if ( !PeerAllowed(from) )
        return;
    if ( !RendezvousTap(from, p) )
        RecvTake(p, from, local);
}

bool ZNDSingle::RecvFilter(const NetAddr &addr, const uint8_t *data, size_t len, uint64_t nowMs)
{
    bool isKnown = false;
    if (SDL_LockMutex(knownMutex) == 0)
    {
        for (const NetAddr &k : known)
            if ( IPCMP(k, addr) )
            {
                isKnown = true;
                break;
            }
        SDL_UnlockMutex(knownMutex);
    }
    if ( isKnown )
        return true;

    bool ok = PreJoinShape(data, len);
    if ( ok && addr.Is6() )
        ok = unknownRate.AllowKey(RateKey64(addr), nowMs, ZNDNET_UNKNOWN_PER_SEC * 60, ZNDNET_UNKNOWN_BURST) &&
             unknownRate48.AllowKey(RateKey48(addr), nowMs, ZNDNET_UNKNOWN_PER_SEC_48 * 60, ZNDNET_UNKNOWN_BURST_48);
    else if ( ok )
        ok = unknownRate.Allow(addr.V4NetHost(), nowMs, ZNDNET_UNKNOWN_PER_SEC * 60, ZNDNET_UNKNOWN_BURST);
    if ( ok && SDL_LockMutex(recvPktListMutex) == 0 )
    {
        ok = recvPktList.size() < ZNDNET_MAX_RAWQ / 2;
        SDL_UnlockMutex(recvPktListMutex);
    }
    if ( !ok )
    {
        unknownDropped++;
        rxDropped++;
    }
    return ok;
}

Pkt *ZNDSingle::Recv_PreparePacket(InRawPkt *pkt)
{
    if (!pkt->Parse())
    {
        // Incorrect packet
        delete pkt;
        return NULL;
    }

    NetUser *from = users.FindByIP(pkt->addr);

    if (pkt->hdr.flags & PKT_FLAG_SYSTEM) // System message
    {
        return new Pkt(pkt, from);
    }
    else if (from) // Not system msg and known user
    {
        // a joined player's data carries its session token: without the right one (another sender using its address)
        // the packet is dropped before it is assembled or acted on
        if ( (pkt->hdr.flags & PKT_FLAG_TOKEN) && Secure::SameU64(pkt->hdr.token, from->token) )
            PinNote(pkt->addr, pkt->local, true);
        else
        {
            tokenRefused++;
            if ( logToken.Take() )
            {
                printf("[MP-NET] host: data for %s (connection %llx) without its session token was ignored (%u so far)\n",
                       from->name.c_str(), (unsigned long long)from->ID, (unsigned)tokenRefused);
                fflush(stdout);
            }
            delete pkt;
            return NULL;
        }

        if (pkt->hdr.flags & PKT_FLAG_PART) // incomplete data, do assembly
        {
            InPartedPkt *parted = Pending_Feed(pkt);
            if ( parted )
                return new Pkt(parted, from);
            // if not complete -> return NULL
        }
        else // not parted packet -> make it
        {
            return new Pkt(pkt, from);
        }
    }
    else // Not system and unknown user -> delete packet
    {
        delete pkt;
    }

    return NULL;
}

void ZNDSingle::ProcessSystemPkt(Pkt* pkt)
{
    if (!pkt)
        return;

    if (pkt->datasz < 1 )
        return;

    MemReader rd(pkt->data + 1, pkt->datasz - 1);

    // a client's acknowledgement of a reasoned disconnect (its connection id and its token after the type): that retry
    // ends. It comes from an address the removed connection used, so it is taken before any user lookup
    if ( pkt->data[0] == SYS_MSG_DISCONNECT && rd.size() == 16 )
    {
        const uint64_t id = rd.readU64();
        const uint64_t token = rd.readU64();
        for ( size_t i = 0; i < reasoned.size(); i++ )
            if ( reasoned[i].id == id && SameAddr(reasoned[i].addr, pkt->addr) &&
                 Secure::SameU64(reasoned[i].token, token) )
            {
                reasoned.erase(reasoned.begin() + i);
                break;
            }
        return;
    }

    if (pkt->user == NULL)
    {
        if ( pkt->data[0] == SYS_MSG_HANDSHAKE || pkt->data[0] == SYS_MSG_JOIN )
        {
            PinNote(pkt->addr, pkt->local, false);   // the challenge, refusal or welcome goes back the way this came
            HandleJoin(pkt);
        }
        return;
    }

    switch(pkt->data[0])
    {
        case SYS_MSG_HANDSHAKE:
            return;   // a joined address's plain handshake: no answer (its connection already holds the seat)
        case SYS_MSG_JOIN:
            // a joined player whose welcome was partly lost (its game sends its echo again until the connection, the
            // session and the member list have all come): all three are sent again, to that address only, at most twice
            // a second, and nobody is admitted twice. Only an echo whose cookie is still good for this address and port is
            // answered (any of the challenges this address was sent: a repeated handshake can bring two, and the guest
            // echoes the last one it got)
            {
                JoinReq req;
                const uint64_t now = ttime.GetTicks();
                if ( now >= pkt->user->reanswerAt && ParseJoin(pkt->data + 1, pkt->datasz - 1, true, &req) &&
                     cookieKey.Check(pkt->addr, req.salt, req.cookie, now) )
                {
                    pkt->user->reanswerAt = now + 500;
                    PinNote(pkt->addr, pkt->local, true);
                    SendWelcome(pkt->user);
                }
            }
            return;
        default:
            break;
    }

    // everything else a joined player sends ends with its session token: a packet without the right one (another
    // sender using that player's address) is ignored before it can act
    if ( rd.size() < 8 )
    {
        TokenRefused(pkt);
        return;
    }
    {
        uint64_t token = 0;
        memcpy(&token, pkt->data + pkt->datasz - 8, 8);
        if ( !Secure::SameU64(token, pkt->user->token) )
        {
            TokenRefused(pkt);
            return;
        }
    }
    PinNote(pkt->addr, pkt->local, true);
    MemReader rt(pkt->data + 1, pkt->datasz - 1 - 8);

    switch(pkt->data[0])
    {
        case SYS_MSG_PING:
            if (rt.size() == 4)
            {
                uint32_t seq = rt.readU32();

                if (seq > pkt->user->pongSeq && seq <= pkt->user->pingSeq)
                {
                    pkt->user->pongSeq = seq;
                    pkt->user->pongTime = ttime.GetTicks();

                    int32_t latence = (pkt->user->pingSeq - seq) * DELAY_PING + (ttime.GetTicks() - pkt->user->pingTime);

                    if (!pkt->user->latence)
                        pkt->user->latence  = latence;
                    else
                        pkt->user->latence = latence + (pkt->user->latence - latence) / (int32_t)LATENCE_OLD_PART;
                }
            }
            break;

        case SYS_MSG_DELIVERED:
            if (rt.size() == 4)
            {
                uint32_t seq = rt.readU32();
                ConfirmReceive( AddrSeq(pkt->addr, seq) );
            }
            break;

        case SYS_MSG_RETRY:
            if (rt.size() == 12)
            {
                uint32_t seq = rt.readU32();
                uint32_t from = rt.readU32();
                uint32_t upto = rt.readU32();
                ConfirmRetry( AddrSeq(pkt->addr, seq), from, upto );
            }
            break;

        case SYS_MSG_SES_LEAVE:
            if (rt.size() == 0)
            {
                printf("[MP-NET] host: %s (connection %llx) left the session\n", pkt->user->name.c_str(), (unsigned long long)pkt->user->ID);
                fflush(stdout);
                DisconnectUser(pkt->user, 0);
                users.Free(pkt->user);
                PublishKnown();
            }
            break;

        case SYS_MSG_DISCONNECT:
            if (rt.size() == 0)
            {
                printf("[MP-NET] host: %s (connection %llx) closed its connection\n", pkt->user->name.c_str(), (unsigned long long)pkt->user->ID);
                fflush(stdout);
                DisconnectUser(pkt->user, 1);
                users.Free(pkt->user);
                PublishKnown();
            }
            break;

        default:
            break;
    }
}

void ZNDSingle::TokenRefused(Pkt *pkt)
{
    tokenRefused++;
    if ( logToken.Take() )
    {
        printf("[MP-NET] host: a packet for %s (connection %llx) without its session token was ignored (%u so far)\n",
               pkt->user ? pkt->user->name.c_str() : "?", pkt->user ? (unsigned long long)pkt->user->ID : 0ULL,
               (unsigned)tokenRefused);
        fflush(stdout);
    }
}

// A join request: the first handshake (service, name, identity: the layout every version sends) or its echo
// (SYS_MSG_JOIN: the challenge's salt and cookie and the join secret, then the same fields). False: malformed.
bool ZNDSingle::ParseJoin(const uint8_t *p, size_t n, bool echo, JoinReq *out)
{
    MemReader rd(p, n);
    if ( echo )
    {
        if ( n < 4 + 8 + 1 )
            return false;
        out->salt = rd.readU32();
        out->cookie = rd.readU64();
        const uint8_t sz = rd.readU8();
        if ( sz > kJoinSecretMax || rd.size() - rd.tell() < sz )
            return false;
        rd.readStr(out->secret, sz);
    }
    if ( rd.size() - rd.tell() < 4 )
        return false;
    const uint8_t servstrSz = rd.readU8();
    const uint8_t namestrSz = rd.readU8();
    const size_t rest = rd.size() - rd.tell();
    // A join identity may follow the name (u8 size + text); games that send none end after the name.
    if ( namestrSz == 0 || servstrSz == 0 || (size_t)namestrSz + servstrSz > rest )
        return false;
    rd.readStr(out->serv, servstrSz);
    rd.readStr(out->name, namestrSz);
    if ( rd.tell() < rd.size() )
    {
        const uint8_t identSz = rd.readU8();
        if ( identSz == 0 || rd.tell() + identSz != rd.size() )
            return false;
        rd.readStr(out->ident, identSz);
    }
    return true;
}

// A join from an address that holds no connection. Nothing is kept for it until it has shown that it receives at its
// address: the first handshake is answered with a challenge (a salt and a keyed hash of the address, the port, the
// time and the salt; no larger than the handshake) and only its echo, checked against this host's key, takes a seat.
// Refusals are answered at once (version, a started or full game, a wrong join secret) and are never larger than the
// request. One address and port holds one connection (a known one goes to the known-user path); one IP address at
// most ZNDNET_MAX_PER_IP; one IP address is admitted at most a few times a minute.
void ZNDSingle::HandleJoin(Pkt *pkt)
{
    const bool echo = pkt->data[0] == SYS_MSG_JOIN;
    JoinReq req;
    if ( !ParseJoin(pkt->data + 1, pkt->datasz - 1, echo, &req) || req.serv.size() != servString.size() ||
         servString.compare(req.serv) != 0 )
        return;   // not a join from this game: no answer at all

    std::string nm = req.name;
    CorrectName(nm);   // before anything prints or compares it
    const size_t reqLen = pkt->_raw_len;   // the whole request: no answer to it is larger

    const bool closed = !session.open || session.closeTimer != 0 || closing || threadsEnd;   // closing counts as closed
    const bool full = !session.HasSlot() || (closed && refuseCode == ERR_CONN_FULL);
    const bool started = closed && refuseCode != ERR_CONN_FULL;

    uint8_t refuse = 0;
    bool homeKeyless = false;   // a keyless home joiner the game decides about: its seat uses up the game's grant
    if ( joinCheck )
        refuse = joinCheck(joinIdent, req.ident, !started, !full);
    else if ( started )
        refuse = ERR_CONN_CLOSED;
    else if ( full )
        refuse = ERR_CONN_FULL;
    if ( refuse == 0 && (closed || full) )   // never let anybody into a closed or full session
        refuse = started ? ERR_CONN_CLOSED : ERR_CONN_FULL;

    if ( !refuse && !echo )
    {
        SendChallenge(pkt->addr, reqLen);
        return;
    }

    if ( !refuse )
    {
        if ( !cookieKey.Check(pkt->addr, req.salt, req.cookie, ttime.GetTicks()) || CookieUsed(pkt->addr, req.salt) )
        {
            // an old, foreign or already used echo: a new challenge (the sender may simply have been slow)
            SendChallenge(pkt->addr, reqLen);
            return;
        }
        const bool outside = OutsideSource(pkt->addr);
        const int rule = joinSecretRule;
        // a joiner that supplies a key must supply the right one, from any source (a home-network source with another
        // game's key is refused, never let in because home sources may join without one)
        const bool needed = rule == SECRET_EVERYONE || (rule == SECRET_OUTSIDE && outside) || !req.secret.empty();
        if ( needed && !joinSecret.empty() && !Secure::SameSecret(joinSecret, req.secret) )
        {
            // a missing or wrong secret counts against the address's admissions a minute: a guesser gets a few tries a
            // minute per address, then no answer at all
            if ( !AdmitAllow(pkt->addr) )
            {
                joinsRefused++;
                return;
            }
            refuse = ERR_CONN_SECRET;
        }
        // a home-network joiner without the secret: the game decides (SetHomeAsk), under every rule that lets it this far
        // (SECRET_OUTSIDE and SECRET_NOBODY: "Friends outside need the invite code" is about outside sources only)
        const HomeAskFn ask = homeAsk;
        if ( !refuse && !outside && req.secret.empty() && ask )
        {
            homeKeyless = true;
            if ( users.FindByName(nm) || SameName(ME.name, nm) )
                refuse = ERR_CONN_NAME;   // the player would be asked about one name and another would get the seat
            else
            {
                const int said = ask(pkt->addr, nm, false);
                if ( said == HOME_ASKING )
                {
                    // nothing kept, no seat: the joiner's next join (once a second) asks again until the player answers
                    if ( PreJoinReply() )
                        SrvSendConnErr(pkt->addr, ERR_CONN_ASKING);
                    return;
                }
                // (a refused question never spends the address's admissions: a correct invite from it still gets in)
                if ( said != HOME_LET_IN )
                    refuse = said == HOME_DENIED ? ERR_CONN_DENIED : ERR_CONN_SECRET;
            }
        }
    }

    if ( !refuse )
    {
        uint32_t sameIp = 0;
        for (NetUserList::iterator it = users.begin(); it != users.end(); it++)
            if ( SameRateKey((*it)->addr, pkt->addr) )   // (IPv6: the same /64)
                sameIp++;
        if ( sameIp >= ZNDNET_MAX_PER_IP )
            refuse = ERR_CONN_FULL;
    }

    if ( refuse == ERR_CONN_VERSION && SDL_LockMutex(refusedMutex) == 0 )
    {
        refusedName = nm;
        refusedIdent = req.ident.substr(0, 64);
        refusedNew = true;
        SDL_UnlockMutex(refusedMutex);
    }

    if ( refuse )
    {
        joinsRefused++;
        if ( logRefused.Take() )
        {
            printf("[MP-NET] join from %s refused (code %d; %u refused so far)\n", nm.c_str(), (int)refuse, (unsigned)joinsRefused);
            fflush(stdout);
        }
        if ( !PreJoinReply() )
            return;
        if ( refuse == ERR_CONN_VERSION && 1 + 3 + joinIdent.size() <= reqLen )
            SrvSendConnErrIdent(pkt->addr);
        else
            SrvSendConnErr(pkt->addr, refuse);   // (4 bytes: smaller than any join request)
        return;
    }

    const int cookieSlot = CookieSlot();
    if ( cookieSlot < 0 )
    {
        // every used echo is still within its cookie's life: admitting another would push one out of the record (and let
        // it be replayed). No answer: its game asks again a second later
        joinsRefused++;
        return;
    }

    if ( !AdmitAllow(pkt->addr) )
    {
        joinsRefused++;
        if ( logAdmit.Take() )
        {
            printf("[MP-NET] join from %s not taken now: too many joins from that address (%u refused so far)\n", nm.c_str(),
                   (unsigned)joinsRefused);
            fflush(stdout);
        }
        return;   // no answer: its game asks again a second later
    }

    if (users.FindByName(nm) || SameName(ME.name, nm))
    {
        if (nm.size() > ZNDNET_USER_NAME_MAX - 5)
            nm.resize( ZNDNET_USER_NAME_MAX - 5 );

        nm += '.';
        std::string base = nm;

        int cnt = 0;
        do
        {
            char bf[10];
            snprintf(bf, sizeof(bf), "%04d", (int)(ttime.GetTicks() % 10000));
            nm = base;
            nm += bf;
            cnt ++;

            if (cnt == 100)
            {
                SrvSendConnErr(pkt->addr, ERR_CONN_NAME);
                return;
            }
        }
        while(users.FindByName(nm) || SameName(ME.name, nm));
    }

    if ( homeKeyless )
    {
        // the seat is given now: the game's grant for this joiner (this endpoint, this name, this hosted session, the
        // lobby still open) is checked once more and used up; anything else is no seat
        const HomeAskFn ask = homeAsk;
        const int said = ask ? ask(pkt->addr, nm, true) : HOME_REFUSE;
        if ( said != HOME_LET_IN )
        {
            joinsRefused++;
            if ( PreJoinReply() )
                SrvSendConnErr(pkt->addr, said == HOME_ASKING ? ERR_CONN_ASKING : said == HOME_DENIED ? ERR_CONN_DENIED : ERR_CONN_SECRET);
            return;
        }
    }

    const uint64_t token = Secure::RandomU64();
    NetUser *usr = token ? users.Alloc() : NULL;

    if (usr == NULL) // No free space (or no token could be made)
    {
        SrvSendConnErr(pkt->addr, ERR_CONN_FULL);
        return;
    }
    CookieUse(cookieSlot, pkt->addr, req.salt);
    usr->addr = pkt->addr;
    usr->rxSeen.Reset();
    usr->pingTime = ttime.GetTicks();
    usr->pingSeq = 0;
    usr->pongTime = usr->pingTime;
    usr->pongSeq = 0;
    usr->status = NetUser::STATUS_CONNECTED;
    usr->ID = GenerateID();
    usr->token = token;
    usr->reanswerAt = 0;
    usr->relayBytes = 0;
    usr->relayAt = 0;
    usr->name = nm;
    usr->latence = 0;
    usr->sesID = 0;
    usr->net = true;
    PinNote(pkt->addr, pkt->local, true);   // a connection's entry is kept over joiners'

    SrvSendConnected(usr, false);
    UserToSession(usr, &session);
    PublishKnown();

    eStatus |= FLAGS_USERS_LIST_UPD;
    Events_Push( new EventNameID(EVENT_USER_ADD, 0, usr->name, usr->ID) );
}

bool ZNDSingle::AdmitAllow(const NetAddr &a)
{
    const uint64_t now = ttime.GetTicks();
    if ( !a.Is6() )
        return admitRate.Allow(a.V4NetHost(), now, ZNDNET_ADMIT_PER_MIN, ZNDNET_ADMIT_BURST);   // (exactly as before)
    return admitRate.AllowKey(RateKey64(a), now, ZNDNET_ADMIT_PER_MIN, ZNDNET_ADMIT_BURST) &&
           admitRate48.AllowKey(RateKey48(a), now, ZNDNET_ADMIT_PER_MIN_48, ZNDNET_ADMIT_BURST_48);
}

void ZNDSingle::SendChallenge(const NetAddr &addr, size_t reqLen)
{
    if ( reqLen < 1 + 1 + 4 + 8 || !cookieKey.ready )
        return;   // (never: every join request is larger) the answer is never larger than the request
    if ( !PreJoinReply() )
        return;
    uint32_t salt = 0;
    Secure::OsRandom(&salt, sizeof(salt));
    RefDataWStream *strm = RefDataWStream::create(16);
    strm->writeU8(SYS_MSG_CHALLENGE);
    strm->writeU32(salt);
    strm->writeU64(cookieKey.Make(addr, (uint32_t)(ttime.GetTicks() / Secure::kCookieStepMs), salt));
    Send_PushData( new SendingData(addr, 0, strm, PKT_FLAG_SYSTEM) );
}

// echoes that took a seat, for as long as their cookie is good: the same echo cannot take another
bool ZNDSingle::CookieUsed(const NetAddr &addr, uint32_t salt)
{
    const uint64_t now = ttime.GetTicks();
    for (const UsedCookie &u : usedCookies)
        if ( u.until > now && SameAddr(u.addr, addr) && u.salt == salt )
            return true;
    return false;
}

// a free place in the record of used echoes (one whose cookie can no longer be good), or -1 when there is none
int ZNDSingle::CookieSlot()
{
    const uint64_t now = ttime.GetTicks();
    for (uint32_t i = 0; i < kUsedCookies; i++)
    {
        const uint32_t k = (usedNext + i) % kUsedCookies;
        if ( usedCookies[k].until <= now )
            return (int)k;
    }
    return -1;
}

void ZNDSingle::CookieUse(int slot, const NetAddr &addr, uint32_t salt)
{
    usedNext = (uint32_t)slot + 1;
    UsedCookie &u = usedCookies[slot];
    u.addr = addr;
    u.salt = salt;
    u.until = ttime.GetTicks() + 2 * Secure::kCookieStepMs + 1000;
}

void ZNDSingle::ProcessRegularPkt(Pkt* pkt)
{
    if (!pkt || !pkt->user)
        return;

    if (pkt->datasz < 1 )
        return;

    MemReader rd(pkt->data + 1, pkt->datasz - 1);

    switch(pkt->data[0])
    {
        case USR_MSG_DATA:
            if (rd.size() > 21)
            {
                uint64_t from = rd.readU64();
                uint8_t  cast = rd.readU8();
                uint64_t to = rd.readU64();
                uint32_t sz = rd.readU32();

                if (rd.size() == sz + rd.tell() && from == pkt->user->ID)
                {
                    if ( cast == 0 )
                    {
                        if (ME.ID == to)
                        {
                            Events_Push( new EventData(EVENT_DATA, pkt->flags & (PKT_FLAG_GARANT | PKT_FLAG_ASYNC),
                                                                   from, false,  to,
                                                                   sz,
                                                                   pkt->data + 1 + rd.tell(),
                                                                   pkt->uchnl ) );
                        }
                        else
                        {
                            NetUser *usr = users.FindByID(to);
                            if (usr && RelayAllowed(pkt->user, smallRelay ? UINT32_MAX : sz))
                            {
                                RefData *dat = USRDataGenData(from, false, to, pkt->data + 1 + rd.tell(), sz);
                                SendingData *snd = new SendingData(usr->addr, usr->GetSeq(), dat, pkt->flags & (PKT_FLAG_GARANT | PKT_FLAG_ASYNC));
                                snd->SetChannel(usr->__idx, pkt->uchnl);
                                Send_PushData(snd);
                            }
                        }
                    }
                    else if ( cast == 1 && to == session.ID )   // (to everyone in this host's session only)
                    {
                        Events_Push( new EventData(EVENT_DATA, pkt->flags & (PKT_FLAG_GARANT | PKT_FLAG_ASYNC),
                                                               from, true,  to,
                                                               sz,
                                                               pkt->data + 1 + rd.tell(),
                                                               pkt->uchnl ) );

                        // (the host and the sender only: nobody to pass it on to)
                        if ( session.users.size() > 2 && RelayAllowed(pkt->user, sz) )
                        {
                            RefData *dat = USRDataGenData(from, true, to, pkt->data + 1 + rd.tell(), sz);
                            SrvSessionBroadcast(&session, dat,  pkt->flags & (PKT_FLAG_GARANT | PKT_FLAG_ASYNC),  pkt->uchnl, pkt->user);
                        }
                    }

                }
            }
            break;

        default:
            break;
    }
}

// Whether `sz` bytes from this player may be passed on to the others now (a byte budget refilled with time; see
// SetSmallRelay). Too large or over budget: this host still takes the message itself, the others do not get it.
bool ZNDSingle::RelayAllowed(NetUser *from, uint32_t sz)
{
    const uint64_t maxMsg = smallRelay ? 1024 : 64 * 1024;
    const uint64_t perSec = smallRelay ? 16 * 1024 : 512 * 1024;
    const uint64_t now = ttime.GetTicks();
    if ( from->relayAt == 0 )
        from->relayBytes = 2 * perSec;
    else
        from->relayBytes = std::min<uint64_t>(2 * perSec, from->relayBytes + (now - from->relayAt) * perSec / 1000);
    from->relayAt = now;
    if ( sz <= maxMsg && sz <= from->relayBytes )
    {
        from->relayBytes -= sz;
        return true;
    }
    relayDropped++;
    if ( logRelay.Take() )
    {
        printf("[MP-NET] host: a message of %u bytes from %s was not passed on to the other players (%u so far)\n",
               (unsigned)sz, from->name.c_str(), (unsigned)relayDropped);
        fflush(stdout);
    }
    return false;
}

void ZNDSingle::InterprocessUpdate()
{
    uint64_t curTime = ttime.GetTicks();

    // the reasoned disconnects again, every 250 ms for up to 10 s after the removal: until the client acknowledges it,
    // or another connection holds that address now (the record is for the removed connection only)
    for ( size_t i = 0; i < reasoned.size(); )
    {
        Reasoned &r = reasoned[i];
        NetUser *now = users.FindByIP(r.addr);
        if ( curTime >= r.until || (now && now->ID != r.id) )
        {
            reasoned.erase(reasoned.begin() + i);
            continue;
        }
        if ( curTime >= r.next )
        {
            SrvSendDisconnectTo(r.addr, r.reason, r.id);
            r.next = curTime + 250;
        }
        i++;
    }

    // what a guest stops sending is not kept: half-received messages expire (and the missing pieces of a guaranteed
    // one are asked for), and this host's guaranteed sends are sent again or let go (both as the client does)
    PendingCheck();
    ConfirmQueueCheck();

    for(NetUserList::iterator it = users.begin() ; it != users.end();)
    {
        NetUser *usr = *it;

        if (usr)
        {
            if (usr->net && usr->IsOnline())
            {
                if (curTime > usr->pongTime + TIMEOUT_USER)
                {
                    printf("[MP-NET] host: %s (connection %llx) is cut off: no answer to its pings for %lld ms (limit %d ms); "
                           "received packets dropped here %u, failed sends %u\n", usr->name.c_str(), (unsigned long long)usr->ID,
                           (long long)(curTime - usr->pongTime), (int)TIMEOUT_USER, (unsigned)rxDropped, (unsigned)sendFailures);
                    fflush(stdout);
                    // a co-op host tells the user why on its disconnect (sent again for a while): this host plays on.
                    // Otherwise (versus) the plain disconnect, as always
                    if ( reasonedTimeout && reasoned.size() < 16 )
                    {
                        Reasoned r;
                        r.id = usr->ID;
                        r.token = usr->token;
                        r.addr = usr->addr;
                        r.reason = DISCONNECT_TIMED_OUT;
                        r.until = curTime + 10000;
                        r.next = curTime + 250;
                        reasoned.push_back(r);
                    }
                    DisconnectUser(usr, 1, reasonedTimeout ? (uint8_t)DISCONNECT_TIMED_OUT : (uint8_t)0);

                    it = users.erase(it);
                    PublishKnown();

                    //Disconnect player
                    continue; //skip it++
                }
                else
                {
                    //Ping
                    if (curTime > usr->pingTime + DELAY_PING)
                    {
                        usr->pingTime = curTime;
                        usr->pingSeq++;
                        SrvSendPing(usr);
                    }
                }
            }
        } // if (usr)

        it++;
    }

    if (session.closeTimer && curTime >= session.closeTimer)
        CloseSession();
}

#ifdef UA_TEST_HOOKS
void ZNDSingle::TestDeafTo(uint64_t id)
{
    if (SDL_LockMutex(eSyncMutex) == 0)
    {
        NetUser *usr = users.FindByID(id);
        if (usr && usr->net)
        {
            testDeafKey = AddrPortKey(usr->addr);
            printf("[MP-NET] host: test: nothing more is taken from %s (connection %llx)\n", usr->name.c_str(), (unsigned long long)id);
            fflush(stdout);
        }
        SDL_UnlockMutex(eSyncMutex);
    }
}
#endif


// the whole welcome again (a joiner missed part of it): its connection, its session and the member list
void ZNDSingle::SendWelcome(NetUser *usr)
{
    SrvSendConnected(usr, false);
    SrvSendSessionJoin(usr, &session, false);
    RefData *dat = SrvDataGenUserList(&session);
    if (dat)
        Send_PushData( MkSendingData(usr, dat, 0, 0) );
}

void ZNDSingle::UserToSession(NetUser *usr, NetSession *ses)
{
    if (!usr || !ses)
        return;

    if (!ses->lobby)
    {
        if (!ses->users.empty())
        {
            RefData *dat = SrvDataGenUserJoin(usr);
            SrvSessionBroadcast(ses, dat, 0, 0, usr); //Send it in sync System channel
        }

        SrvSendSessionJoin(usr, ses, false);
    }

    ses->users.push_back(usr);

    if (usr->net)
    {
        RefData *dat = SrvDataGenUserList(ses);
        if (dat)
            Send_PushData( MkSendingData(usr, dat, 0, 0) ); //Send it in sync System channel
    }
}

void ZNDSingle::DisconnectUser(NetUser *usr, uint8_t type, uint8_t reason)
{
    if (!usr || !usr->net)
        return;

    Send_Clear(usr->addr);
    Confirm_Clear(usr->addr);
    Pending_Clear(usr->addr);
    PinRelease(usr->addr);   // its farewell still leaves from the same address; then joiners may take the entry

    session.users.remove(usr); // Remove this luser

    if (!session.users.empty()) // If anybody is alive
    {
        // Make packets for another users about usr is leave
        RefData *datLeave = SrvDataGenUserLeave(usr, type);
        SrvSessionBroadcast(&session, datLeave, 0, 0, usr); //Send it in sync System channel
    }

    Events_Push( new EventNameID(EVENT_USER_LEAVE, type, usr->name, usr->ID) );
    eStatus |= FLAGS_USERS_LIST_UPD;

    SrvSendDisconnect(usr, reason); //Send to user disconnect msg (with the reason, when the host gave one)

    usr->status = NetUser::STATUS_DISCONNECTED;
}

void ZNDSingle::ShowSession(bool show)
{
    if (SDL_LockMutex(eSyncMutex) == 0)
    {
        session.open = show;
        SDL_UnlockMutex(eSyncMutex);
    }
}

void ZNDSingle::CloseSession()
{
    Send_Clear();
    Confirm_Clear();
    Pending_Clear();

    for(NetUserList::iterator it = session.users.begin(); it != session.users.end(); it = session.users.erase(it))
    {
        NetUser *usr = *it;
        if (usr)
        {
            if (usr->net)
            {
                SrvSendDisconnect(usr); //Send to user disconnect msg

                users.Free(usr);
            }
        }
    }

    eStatus = 0;
    ME.status = NetUser::STATUS_DISCONNECTED;
    Events_Push( new Event(EVENT_DISCONNECT, ERR_DISCONNECT_SERVER) );

    threadsEnd = true;
}

// A co-op host leaving: its session closes now. Admission closes under the state lock before the members are listed (a
// join being handled waits for that lock and is then refused as closed, and none is taken after it); every member is
// sent its disconnect with the reason in a short, bounded burst (three copies at once, two more 40 ms apart) before the
// caller stops the threads, whose send thread's last pass delivers what is still queued. Ordinary versus keeps
// CloseSession(closeTime).
void ZNDSingle::CloseSessionNow(uint8_t reason)
{
    std::vector<std::pair<NetAddr, uint64_t>> told;
    if (SDL_LockMutex(eSyncMutex) != 0)
        return;
    if (threadsEnd || closing)
    {
        SDL_UnlockMutex(eSyncMutex);
        return;
    }
    closing = true;
    session.open = false;

    Send_Clear();
    Confirm_Clear();
    Pending_Clear();
    reasoned.clear();

    for(NetUserList::iterator it = session.users.begin(); it != session.users.end(); it = session.users.erase(it))
    {
        NetUser *usr = *it;
        if (usr && usr->net && usr != &ME)   // (the host's own entry: nobody to tell)
        {
            told.push_back(std::make_pair(usr->addr, (uint64_t)usr->ID));
            SrvSendDisconnect(usr, reason);
            users.Free(usr);
        }
    }

    eStatus = 0;
    ME.status = NetUser::STATUS_DISCONNECTED;
    Events_Push( new Event(EVENT_DISCONNECT, ERR_DISCONNECT_SERVER) );
    SDL_UnlockMutex(eSyncMutex);

    for (int copy = 0; copy < 2; copy++)
    {
        SDL_Delay(40);
        for (const auto &t : told)
            SrvSendDisconnectTo(t.first, reason, t.second);
    }
    printf("[MP-NET] host: the session is closed now (reason %d): %d player(s) told, 5 copies each\n", (int)reason, (int)told.size());
    fflush(stdout);
    threadsEnd = true;
}

void ZNDSingle::CloseSession(uint32_t closeTime)
{
    if (SDL_LockMutex(eSyncMutex) == 0)
    {
        if (!session.closeTimer)
        {
            if (closeTime > 60000)
                closeTime = 60000;

            session.closeTimer = ttime.GetTicks() + closeTime;

            RefDataWStream *dat = RefDataWStream::create(8);
            dat->writeU8(SYS_MSG_SES_CLOSE);
            dat->writeU32(closeTime);

            SrvSessionBroadcast(&session, dat, PKT_FLAG_SYSTEM, 0, NULL);

            Events_Push( new Event(EVENT_SESSION_END, closeTime) );
        }
        SDL_UnlockMutex(eSyncMutex);
    }
}

void ZNDSingle::SetSessionName(const std::string &name)
{
    if (SDL_LockMutex(eSyncMutex) == 0)
    {
        session.name = name;
        SDL_UnlockMutex(eSyncMutex);
    }
}

void ZNDSingle::KickUser(uint64_t _ID)
{
    KickUserWhy(_ID, 0);
}

void ZNDSingle::KickUserWhy(uint64_t _ID, uint8_t reason)
{
    if (SDL_LockMutex(eSyncMutex) == 0)
    {
        NetUser *usr = users.FindByID(_ID);
        if (usr && usr->net)
        {
            if ( reason && reasoned.size() < 16 )
            {
                Reasoned r;
                r.id = _ID;
                r.token = usr->token;
                r.addr = usr->addr;
                r.reason = reason;
                r.until = ttime.GetTicks() + 10000;
                r.next = ttime.GetTicks() + 250;
                reasoned.push_back(r);
            }
            printf("[MP-NET] host: %s (connection %llx) is removed (reason %d)\n", usr->name.c_str(), (unsigned long long)usr->ID, (int)reason);
            fflush(stdout);
            DisconnectUser(usr, 2, reason);
            users.Free(usr);
            PublishKnown();
        }

        SDL_UnlockMutex(eSyncMutex);
    }
}

bool ZNDSingle::GetUsers(UserInfoVect &dst)
{
    if (!ME.IsOnline())
        return false;

    if (SDL_LockMutex(eSyncMutex) == 0)
    {
        dst.resize(session.users.size());

        uint32_t i = 0;
        for(NetUserList::iterator it = session.users.begin(); it != session.users.end(); it++)
        {
            dst[i] = *(*it);

            if ((*it) == &ME)
                dst[i].lead = true;

            i++;
        }

        SDL_UnlockMutex(eSyncMutex);
    }
    return true;
}

bool ZNDSingle::GetUser(UserInfo &dst, const char *name)
{
    if (!ME.IsOnline())
        return false;

    bool res = false;

    if (SDL_LockMutex(eSyncMutex) == 0)
    {
        for(NetUserList::iterator it = session.users.begin(); it != session.users.end(); it++)
        {
            if ( strcmp( (*it)->name.c_str(), name ) == 0 )
            {
                dst = **it;
                if ((*it) == &ME)
                    dst.lead = true;

                res = true;
                break;
            }
        }

        SDL_UnlockMutex(eSyncMutex);
    }
    return res;
}

bool ZNDSingle::GetUser(UserInfo &dst, uint64_t _ID)
{
    if (!ME.IsOnline())
        return false;

    bool res = false;

    if (SDL_LockMutex(eSyncMutex) == 0)
    {
        for(NetUserList::iterator it = session.users.begin(); it != session.users.end(); it++)
        {
            if ( (*it)->ID == _ID )
            {
                dst = **it;
                if ((*it) == &ME)
                    dst.lead = true;

                res = true;
                break;
            }
        }

        SDL_UnlockMutex(eSyncMutex);
    }
    return res;
}

void ZNDSingle::SendData(uint64_t to, void *data, uint32_t sz, uint8_t flags, uint8_t channel)
{
    if (!data || !sz)
        return;

    flags &= (PKT_FLAG_GARANT | PKT_FLAG_ASYNC);

    if (channel >= ZNDNET_USER_SCHNLS)
        channel = ZNDNET_USER_SCHNLS - 1;

    if (SDL_LockMutex(eSyncMutex) == 0)
    {
        NetUser *usr = users.FindByID(to);
        if (usr)
        {
            RefData *rfdat = USRDataGenData(ME.ID, false, to, data, sz);

            SendingData *snd = new SendingData(usr->addr, usr->GetSeq(), rfdat, flags);
            snd->SetChannel(usr->__idx, channel);
            Send_PushData(snd);
        }
        SDL_UnlockMutex(eSyncMutex);
    }
}

void ZNDSingle::BroadcastData(void *data, uint32_t sz, uint8_t flags, uint8_t channel)
{
    if (!data || !sz)
        return;

    flags &= (PKT_FLAG_GARANT | PKT_FLAG_ASYNC);

    if (channel >= ZNDNET_USER_SCHNLS)
        channel = ZNDNET_USER_SCHNLS - 1;

    if (SDL_LockMutex(eSyncMutex) == 0)
    {
        RefData *rfdat = USRDataGenData(ME.ID, true, session.ID, data, sz);

        SrvSessionBroadcast(&session, rfdat,  flags,  channel, &ME);

        SDL_UnlockMutex(eSyncMutex);
    }
}

uint64_t ZNDSingle::GetMyID()
{
    return ME.ID;
}

std::string ZNDSingle::GetMyName()
{
    return ME.name;
}

uint64_t ZNDSingle::GetMySesID()
{
    return ME.sesID;
}


}
