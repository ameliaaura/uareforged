#include "zndNet.h"
#include <algorithm>

namespace ZNDNet
{

ZNDClient::ZNDClient(const std::string &servstring)
: ZNDNet(servstring)
{
    cSessionsReqTimeNext = 0;
    cME.status = NetUser::STATUS_DISCONNECTED;
    eStatus = 0;
}

Pkt *ZNDClient::Recv_PreparePacket(InRawPkt *pkt)
{
    if (!pkt->Parse())
    {
        // Incorrect packet
        delete pkt;
        return NULL;
    }


    if (pkt->hdr.flags & PKT_FLAG_SYSTEM) // System message
    {
        return new Pkt(pkt, NULL);
    }
    else
    {
        if (pkt->hdr.flags & PKT_FLAG_PART) // incomplete data, do assembly
        {
            InPartedPkt *parted = Pending_Feed(pkt);
            if ( parted )
                return new Pkt(parted, NULL);
            // if not complete -> return NULL
        }
        else // not parted packet -> make it
        {
            return new Pkt(pkt, NULL);
        }
    }

    return NULL;
}

void ZNDClient::ProcessSystemPkt(Pkt* pkt)
{
    if (!pkt)
        return;

    if (pkt->datasz < 1 )
        return;

    MemReader rd(pkt->data + 1, pkt->datasz - 1);

    switch(pkt->data[0])
    {
        case SYS_MSG_CONNECTED:
            {
                // whole before anything is taken: lobby flag, id, name, and this connection's nonzero session token
                const size_t nameAt = 1 + 8;
                if ( rd.size() < nameAt + 1 || rd.size() != nameAt + 1 + pkt->data[1 + nameAt] + 8 )
                    break;
                uint64_t tok = 0;
                memcpy(&tok, pkt->data + pkt->datasz - 8, 8);
                if ( tok == 0 )
                    break;
                if (cME.status == NetUser::STATUS_CONNECTING)
                {
                    cServHasLobby = rd.readU8() != 0;
                    uint64_t ID = rd.readU64();
                    std::string nm;
                    rd.readSzStr(nm);
                    Secure::CleanName(nm, ZNDNET_USER_NAME_MAX);   // a host's text is cleaned before anything shows it
                    cME.name = nm;
                    cME.ID = ID;
                    sysToken = rd.readU64();   // the session token this connection's later packets carry
                    cME.status = NetUser::STATUS_CONNECTED;

                    Events_Push( new EventNameID(EVENT_CONNECTED, cServHasLobby, cME.name, cME.ID) );

                    cTimeOut = ttime.GetTicks() + TIMEOUT_USER;
                    cJoinUntil = ttime.GetTicks() + TIMEOUT_CONNECT;   // the rest of the welcome is asked for until then
                }
            }
            break;

        case SYS_MSG_DISCONNECT:
            {
                uint8_t reason = 0;
                if ( rd.size() >= 1 )
                    reason = rd.readU8();   // the host said why (a newer host; older ones send no byte)
                if ( rd.size() >= 9 )
                {
                    // ... and for which connection: one meant for another connection (an earlier one at this address)
                    // is not this client's
                    const uint64_t forId = rd.readU64();
                    if ( cME.ID == 0 || forId != cME.ID )
                        break;
                    RefDataWStream *ack = RefDataWStream::create(20);   // told: the host stops sending it
                    ack->writeU8(SYS_MSG_DISCONNECT);
                    ack->writeU64(forId);
                    ack->writeU64(sysToken);   // (always 8 bytes here: the host tells the ack by its size)
                    Send_PushData( new SendingData(cServAddress, 0, ack, PKT_FLAG_SYSTEM) );
                }
                if ( !SetEnd(END_CLOSED, reason) )
                    break;   // an earlier cause of this attempt stands
                eStatus = 0;
                threadsEnd = true;
                printf("[MP-NET] the host closed this computer's connection (reason %d)\n", (int)reason);
                fflush(stdout);
                Events_Push( new Event(EVENT_DISCONNECT, ERR_DISCONNECT_SERVER) );
            }
            break;

        case SYS_MSG_SES_JOIN:
            {
                if ( cME.status != NetUser::STATUS_CONNECTED )
                    break;   // joining a session needs the connection first (a reordered reply is ignored: asked again)
                {
                    // whole before anything is taken: leader flag, session id, name, then (optionally) the host's id
                    const size_t nameAt = 1 + 8;
                    if ( rd.size() < nameAt + 1 )
                        break;
                    const size_t base = nameAt + 1 + pkt->data[1 + nameAt];
                    if ( rd.size() != base && rd.size() != base + 8 )
                        break;
                }
                const bool lead = (rd.readU8() == 1);
                const uint64_t sid = rd.readU64();
                if ( (eStatus & FLAGS_SESSION_JOINED) && sid == cME.sesID )
                    break;   // a repeat of the join this connection already took (the host answers a repeated echo)
                // a member list that came before the join (reordered) is this session's: only a move from another
                // session makes the list on hand stale
                const bool otherSession = cME.sesID != 0 && sid != cME.sesID;
                cLeader = lead;
                cME.sesID = sid;
                rd.readSzStr( cJoinedSessionName );
                // the session's name (its level field first): control bytes become spaces, at most 64 bytes
                if ( cJoinedSessionName.size() > kSessionNameMax )
                    cJoinedSessionName.resize(kSessionNameMax);
                for (char &c : cJoinedSessionName)
                    if ( (uint8_t)c < 0x20 || (uint8_t)c == 0x7F )
                        c = ' ';
                cHostID = 0;
                if ( rd.size() - rd.tell() >= 8 )
                    cHostID = rd.readU64();   // the host's user id, sent with the join
                if ( otherSession )
                    eStatus &= ~(FLAGS_USERS_LIST_GET | FLAGS_USERS_LIST_UPD);
                eStatus |= FLAGS_SESSION_JOINED;

                Events_Push( new EventNameID(EVENT_SESSION_JOIN, 0, cJoinedSessionName, cME.sesID) );
            }
            break;

        case SYS_MSG_SES_LEAVE:
            {
                cLeader = false;
                cME.sesID = 0;
                eStatus &= ~(FLAGS_SESSION_JOINED | FLAGS_USERS_LIST_GET | FLAGS_USERS_LIST_UPD);

                Events_Push( new Event(EVENT_SESSION_LEAVE, rd.readU8()) );
            }
            break;

        case SYS_MSG_SES_LEAD:
            {
                if (cME.sesID)
                {
                    cLeader = (rd.readU8() == 1);
                    Events_Push( new Event(EVENT_SESSION_LEAD, cLeader ? 1 : 0) );
                }
            }
            break;

        case SYS_MSG_PING:
            if (rd.size() == 4)
            {
                uint32_t seq = rd.readU32();
                RefDataWStream *rfdat = RefDataWStream::create();
                rfdat->writeU8(SYS_MSG_PING);
                rfdat->writeU32(seq);
                AppendToken(rfdat);

                Send_PushData( new SendingData(cServAddress, 0, rfdat, PKT_FLAG_SYSTEM) );

                cTimeOut = ttime.GetTicks() + TIMEOUT_USER;
                cLastPing = ttime.GetTicks();
            }
            break;

        case SYS_MSG_DELIVERED:
            if (rd.size() == 4)
            {
                uint32_t seq = rd.readU32();
                ConfirmReceive( AddrSeq(cServAddress, seq) );
            }
            break;

        case SYS_MSG_RETRY:
            if (rd.size() == 12)
            {
                uint32_t seq = rd.readU32();
                uint32_t from = rd.readU32();
                uint32_t upto = rd.readU32();
                ConfirmRetry( AddrSeq(cServAddress, seq), from, upto );
            }
            break;

        case SYS_MSG_CHALLENGE:
            // the host asks this computer to show it receives at its address: the join is sent again with the echo
            if ( cME.status == NetUser::STATUS_CONNECTING && rd.size() == 12 )
            {
                if ( cCand.Count() > 1 )
                {
                    // two ways to the host: the first challenge decides, the other way is dropped
                    const bool first = !cCand.Decided();
                    if ( !cCand.Choose(pkt->addr) )
                        break;
                    cServAddress = cCand.Current();
                    if ( first )
                    {
                        printf("[MP-NET] join: the host answered over %s\n", HeldChosen() ? "the home network" : cServAddress.Is6() ? "IPv6"
                                                                              : "IPv4 (no answer over IPv6 in time)");
                        fflush(stdout);
                    }
                }
                cSalt = rd.readU32();
                cCookie = rd.readU64();
                cHaveCookie = true;
                SendConnect();
            }
            break;

        case SYS_MSG_SES_CLOSE:
            if (rd.size() == sizeof(uint32_t))
            {
                if (eStatus & FLAGS_SESSION_JOINED)
                    Events_Push( new Event(EVENT_SESSION_END, rd.readU32()) );
            }
            break;

        case SYS_MSG_CONNERR:
            if (cME.status == NetUser::STATUS_CONNECTING && rd.size() >= 1)
            {
                uint8_t type = rd.readU8();
                if ( rd.size() == 1 && type == ERR_CONN_ASKING )
                {
                    // the host's player is asked whether this computer may come in: the join goes on (sent once a
                    // second, each answered so) for up to ASK_WAIT from the first such answer
                    const uint64_t now = ttime.GetTicks();
                    if ( !cAsking )
                    {
                        cAsking = true;
                        cAskSince = now;
                        printf("[MP-NET] join: the host's player is asked to let this computer in\n");
                        fflush(stdout);
                    }
                    const uint64_t until = std::min<uint64_t>(now + cConnectWait, cAskSince + ASK_WAIT);
                    if ( until > cTimeOut )
                        cTimeOut = until;
                }
                else if ( rd.size() == 1 && (type == ERR_CONN_FULL || type == ERR_CONN_NAME || type == ERR_CONN_CLOSED || type == ERR_CONN_SECRET ||
                                              type == ERR_CONN_DENIED) )
                {
                    if ( !SetEnd(END_REFUSED, 0) )
                        break;
                    threadsEnd = true; //Go to
                    Events_Push( new EventNameID(EVENT_CONNERR, type, std::string(), 0) );
                }
                else if ( type == ERR_CONN_VERSION )
                {
                    // the server's identity, so the player can be told which version the host runs
                    std::string ident;
                    if ( rd.size() >= 2 )
                    {
                        uint8_t n = rd.readU8();
                        if ( (size_t)n + 2 == rd.size() )
                            rd.readStr(ident, n);
                    }
                    if ( !SetEnd(END_REFUSED, 0) )
                        break;
                    threadsEnd = true;
                    Events_Push( new EventNameID(EVENT_CONNERR, type, ident, 0) );
                }
            }
            break;

        default:
            break;
    }
}

void ZNDClient::ProcessRegularPkt(Pkt* pkt)
{
    if (!pkt)
        return;

    if (pkt->datasz < 1 )
        return;

    MemReader rd(pkt->data + 1, pkt->datasz - 1);

    switch(pkt->data[0])
    {
        case USR_MSG_LIST_GAMES: //New sessions list arrived -> mark it's
            {
                if (rd.size() < 4)
                    return;

                uint32_t numSessions = rd.readU32();
                if ( numSessions > ZNDNET_MAX_LIST || (size_t)numSessions * 18 > rd.size() - rd.tell() )
                    return;   // more entries than the packet can hold: malformed

                eStatus &= (~FLAGS_SESSIONS_LIST_GET);

                cSessions.resize(numSessions);

                for(uint32_t i = 0; i < numSessions; i++)
                {
                    SessionInfo *inf = &cSessions[i];
                    inf->ID = rd.readU64();
                    inf->players = rd.readU32();
                    inf->max_players = rd.readU32();
                    inf->pass = (rd.readU8() > 0 ? true : false);
                    rd.readSzStr(inf->name);
                }

                eStatus |= FLAGS_SESSIONS_LIST_GET | FLAGS_SESSIONS_LIST_UPD;
                Events_Push( new Event(EVENT_SESSION_LIST, 0) );
            }
            break;

        case USR_MSG_SES_USERLIST:
            {
                if (rd.size() < 4)
                    return;

                uint32_t numUsers = rd.readU32();
                if ( numUsers > ZNDNET_MAX_LIST || (size_t)numUsers * 9 > rd.size() - rd.tell() )
                    return;   // more entries than the packet can hold: malformed

                // read into a temporary list; take it only when every record was read whole and ids are unique
                UserInfoVect tmp(numUsers);
                for(uint32_t i = 0; i < numUsers; i++)
                {
                    UserInfo *inf = &tmp[i];
                    if ( rd.size() - rd.tell() < 9 )
                        return;
                    inf->ID = rd.readU64();
                    const size_t want = rd.size() > rd.tell() ? (uint8_t)pkt->data[1 + rd.tell()] : 0;
                    if ( rd.readSzStr(inf->name) != want )
                        return;
                    Secure::CleanName(inf->name, ZNDNET_USER_NAME_MAX);
                    for (uint32_t k = 0; k < i; k++)
                        if ( tmp[k].ID == inf->ID )
                            return;
                }

                if ( eStatus & FLAGS_USERS_LIST_GET )
                {
                    // the same list again (the host repeats it with a repeated welcome): nothing changes, no event
                    bool same = tmp.size() == cUsers.size();
                    for (size_t i = 0; same && i < tmp.size(); i++)
                        same = tmp[i].ID == cUsers[i].ID && tmp[i].name == cUsers[i].name;
                    if ( same )
                        return;
                }

                eStatus &= (~FLAGS_USERS_LIST_GET);
                cUsers.swap(tmp);

                eStatus |= FLAGS_USERS_LIST_GET | FLAGS_USERS_LIST_UPD;
                Events_Push( new Event(EVENT_USER_LIST, 0) );
            }
            break;

        case USR_MSG_SES_USERJOIN: //Somebody join to session where you
            {
                UserInfo inf;
                inf.lead = false;

                if ( rd.size() < 9 || rd.size() != 9 + (size_t)pkt->data[1 + 8] )
                    return;   // the name's length must match what came
                inf.ID = rd.readU64();
                rd.readSzStr(inf.name);
                Secure::CleanName(inf.name, ZNDNET_USER_NAME_MAX);

                // bounded and unique: a repeated join replaces nothing and adds nothing
                for (const UserInfo &u : cUsers)
                    if ( u.ID == inf.ID )
                        return;
                if ( cUsers.size() >= ZNDNET_MAX_LIST )
                    return;

                cUsers.push_back(inf);

                eStatus |= FLAGS_USERS_LIST_UPD;
                Events_Push( new EventNameID(EVENT_USER_ADD, 0, inf.name, inf.ID) );
            }
            break;

        case USR_MSG_SES_USERLEAVE: //Somebody leav session where you
            {
                uint64_t UID = rd.readU64();
                uint8_t tp = rd.readU8();

                for(UserInfoVect::iterator it = cUsers.begin(); it != cUsers.end(); it++)
                {
                    if (it->ID == UID)
                    {
                        Events_Push( new EventNameID(EVENT_USER_LEAVE, tp, it->name, it->ID) );
                        cUsers.erase(it);
                        eStatus |= FLAGS_USERS_LIST_UPD;
                        break;
                    }
                }
            }
            break;

        case USR_MSG_DATA:
            if (rd.size() > 21)
            {
                uint64_t from = rd.readU64();
                uint8_t  cast = rd.readU8();
                uint64_t to = rd.readU64();
                uint32_t sz = rd.readU32();

                if (rd.size() == sz + rd.tell())
                {
                    if ( (cast == 0 && to == cME.ID) ||
                         (cast == 1 && to == cME.sesID) )
                    {
                        Events_Push( new EventData(EVENT_DATA, pkt->flags & (PKT_FLAG_GARANT | PKT_FLAG_ASYNC),
                                                   from, (cast == 1 ? true : false),  to,
                                                   sz,
                                                   pkt->data + 1 + rd.tell(),
                                                   pkt->uchnl ) );
                    }
                }
            }
            break;

        default:
            break;
    }
}


bool ZNDClient::ProbeSocket(const NetAddr &source6)
{
    if ( sock || cME.status != NetUser::STATUS_DISCONNECTED ) return false;
    sock = SDLNet_UDP_Open(0);
    probing = sock != nullptr;
    if ( probing && source6.Is6() && sock6.Open(0, &source6) )
    {
        cReply6 = source6;
        cReply6.SetPort(sock6.Port());
    }
    return probing;
}

void ZNDClient::CancelProbe()
{
    if ( !probing ) return;
    SDLNet_UDP_Close(sock);
    sock = nullptr;
    sock6.Close();
    cReply6 = {};
    probing = false;
}

void ZNDClient::ProbeFrame()
{
    if ( !probing ) return;
    RendezvousSend();
    uint8_t bytes[2048];
    UDPpacket packet = {};
    packet.data = bytes;
    packet.maxlen = sizeof(bytes);
    packet.channel = -1;
    UDPpacket *packets[] = {&packet, nullptr};
    for ( int i = 0; i < 8 && SDLNet_UDP_RecvV(sock, packets) > 0; ++i )
        RendezvousTap(FromIPaddress(packet.address), &packet);
}

bool ZNDClient::Start(const std::string &name, const NetAddr &addr)
{
    return StartCandidates(name, &addr, 1, NetAddr());
}

bool ZNDClient::StartCandidates(const std::string &name, const NetAddr *addrs, int n, const NetAddr &bind6, const NetAddr *hold)
{
    cEnd = 0;   // a new attempt: its own record
    if (cME.status != NetUser::STATUS_DISCONNECTED)
        return false;

    mode = MODE_CLIENT;
    if ( !probing )
        sock = cLocalPort ? SDLNet_UDP_Open(cLocalPort) : NULL;
    probing = false;
    if ( !sock )
        sock = SDLNet_UDP_Open(0);
    if ( !sock )
        return false;
#ifdef UA_TEST_HOOKS
    // test builds: UA_TEST_SEND_DELAY_MS=<ms>: everything this guest sends leaves that late (a slow link)
    if ( const char *d = getenv("UA_TEST_SEND_DELAY_MS") )
    {
        testSendDelayMs = (uint32_t)std::max(0, std::min(20000, atoi(d)));
        printf("[MP-NET] test: everything this guest sends leaves %u ms late\n", (unsigned)testSendDelayMs);
        fflush(stdout);
    }
    // test builds: UA_TEST_GUEST_LOOPBACK_SRC=1 sends from 127.0.0.1 whatever the host's address (src/netlib/udpio.h)
    if ( sock && getenv("UA_TEST_GUEST_LOOPBACK_SRC") )
    {
        printf("[MP-NET] test: this guest sends from the loopback address: %s\n", UdpIo::TestBindLoopback(sock) ? "yes" : "not possible");
        fflush(stdout);
    }
#endif
    const IPaddress *local = sock ? SDLNet_UDP_GetPeerAddress(sock, -1) : NULL;
    cBoundPort = local ? HostOrderPort(*local) : 0;

    // IPv6: its own socket, only when the host has an IPv6 address (none opens: that address is left out)
    bool need6 = false, six = false;
    for ( int i = 0; i < n; i++ )
        need6 = need6 || addrs[i].Is6();
    // Keep the exact socket advertised during short-code lookup. A
    // different route needs the system's selected source instead.
    if ( sock6.Opened() && need6 && wantIPv6 && bind6.Is6() && !memcmp(bind6.ip, cReply6.ip, 16) )
        six = true;
    else
    {
        sock6.Close();
        cReply6 = {};
    }
    if ( need6 && wantIPv6 && !six )
    {
        // Prefer the same numeric port on both sockets, including a rejoin.
        const NetAddr *bind = bind6.Is6() ? &bind6 : nullptr;
        six = sock6.Open(cBoundPort, bind) || (cBoundPort && sock6.Open(0, bind));
        if ( six && bind )
        {
            cReply6 = *bind;
            cReply6.SetPort(sock6.Port());
        }
    }
    NetAddr use[JoinCandidates::kMax];
    int k = 0;
    for ( int i = 0; i < n && k < JoinCandidates::kMax; i++ )
        if ( addrs[i].Is4() || (addrs[i].Is6() && six) )
            use[k++] = addrs[i];
    if ( need6 )
    {
        printf("[MP-NET] join: %s\n", six ? (k > 1 ? "IPv6 first, IPv4 as well after 250 ms" : "over IPv6")
                                         : "no IPv6 socket on this computer: IPv4 only");
        fflush(stdout);
    }
    if ( !k )
    {
        SDLNet_UDP_Close(sock);
        sock = nullptr;
        sock6.Close();
        return false;
    }
    cCand.Begin(use, k, ttime.GetTicks(), hold);
    if ( cCand.held >= 0 )
    {
        printf("[MP-NET] join: the host's home-network address is held back until this computer is known to be in its home\n");
        fflush(stdout);
    }
    cServAddress = cCand.Current();
    NetAddr watch, watch6;
    for ( int i = 0; i < k; i++ )
        if ( use[i].Is4() )
            watch = use[i];
        else
            watch6 = use[i];
    cME.name = name;
    cME.status = NetUser::STATUS_CONNECTING;
    sysToken = 0;
    cHaveCookie = false;
    cJoinUntil = 0;
    cAsking = false;
    cRxSeen.Reset();

    eStatus = 0;

    cSessionsReqTimeNext = 0;
    cSessionsMakeRequest = false;

    cTimeOut = ttime.GetTicks() + cConnectWait;
    rendezvous.WatchHost(watch.V4Number(), watch.Port(), watch6);

    // Set the retry clock before the update thread can look at it.
    SendConnect();
    if ( StartThreads(_RecvThread, _SendThread, _UpdateThread) )
        return true;
    cME.status = NetUser::STATUS_DISCONNECTED;
    return false;
}

// The join: the handshake (service, name, identity: the layout every version sends, so an older host can still tell
// this game it differs), or, once the host's challenge came, its echo (SYS_MSG_JOIN: salt, cookie, join secret, then
// the same fields). Sent again every second until the host answers (src/netlib/client.cpp InterprocessUpdate).
void ZNDClient::SendConnect(int only)
{
    RefDataWStream *rfdata = RefDataWStream::create();
    if ( cHaveCookie )
    {
        rfdata->writeU8(SYS_MSG_JOIN);
        rfdata->writeU32(cSalt);
        rfdata->writeU64(cCookie);
        rfdata->writeU8(joinSecret.size());
        rfdata->writeStr(joinSecret);
    }
    else
        rfdata->writeU8(SYS_MSG_HANDSHAKE);
    rfdata->writeU8(servString.size());
    rfdata->writeU8(cME.name.size());
    rfdata->writeStr(servString);
    rfdata->writeStr(cME.name);
    if ( !joinIdent.empty() && joinIdent.size() <= 255 )
    {
        rfdata->writeU8(joinIdent.size());
        rfdata->writeStr(joinIdent);
    }

    const uint64_t now = ttime.GetTicks();
    if ( cCand.Count() <= 1 || cCand.Decided() )
    {
        cConnectSentAt = now;
        Send_PushData( new SendingData(cServAddress, 0, rfdata, PKT_FLAG_SYSTEM));   // (one address: exactly as before)
        return;
    }
    if ( only < 0 )
        cConnectSentAt = now;
    // Take every reference before publishing the first one. The send thread may finish
    // a datagram (and release its buffer) as soon as Send_PushData unlocks the queue.
    SendingData *batch[JoinCandidates::kMax];
    int count = 0;
    for ( int i = 0; i < cCand.Count(); i++ )
        if ( only < 0 ? cCand.Live(i, now) : i == only )
            batch[count++] = new SendingData(cCand.cand[i], 0, rfdata, PKT_FLAG_SYSTEM);
    if ( !count )
        delete rfdata;
    for ( int i = 0; i < count; i++ )
        Send_PushData(batch[i]);
}


void ZNDClient::RequestGamesList()
{
    RefDataWStream *rfdata = RefDataWStream::create();
    rfdata->writeU8(SYS_MSG_LIST_GAMES);
    rfdata->writeU64(cME.ID);

    Send_PushData( new SendingData(cServAddress, 0, rfdata, PKT_FLAG_SYSTEM));
}

uint8_t ZNDClient::GetStatus()
{
    return cME.status;
}

bool ZNDClient::GetSessions(SessionInfoVect &dst)
{
    if ( !cME.IsOnline() )
        return false;

    if ( !(eStatus & FLAGS_SESSIONS_LIST_GET) )
        return false;

    bool res = false;

    if (SDL_LockMutex(eSyncMutex) == 0)
    {
        if (eStatus & FLAGS_SESSIONS_LIST_GET)
        {
            eStatus &= (~FLAGS_SESSIONS_LIST_UPD);
            dst = cSessions;
            res = true;
        }
        SDL_UnlockMutex(eSyncMutex);
    }

    return res;
}

void ZNDClient::RequestSessions()
{
    if ( !cME.IsOnline() )
        return;

    cSessionsMakeRequest = true;
}



void ZNDClient::CreateSession(const std::string &name, const std::string &pass, uint32_t max_players)
{
    if ( !cME.IsOnline() )
        return;

    if ( !SessionCheckName(name) || ( pass.size() > 0 && !SessionCheckPswd(pass) ))
        return;

    RefDataWStream *rfdata = RefDataWStream::create();
    rfdata->writeU8(SYS_MSG_SES_CREATE);
    rfdata->writeSzStr(name);
    rfdata->writeU32(max_players);
    rfdata->writeSzStr(pass);

    Send_PushData( new SendingData(cServAddress, 0, rfdata, PKT_FLAG_SYSTEM));
}

void ZNDClient::JoinSession(uint64_t SID, const std::string &pass)
{
    if ( !cME.IsOnline() )
        return;

    RefDataWStream *rfdata = RefDataWStream::create();
    rfdata->writeU8(SYS_MSG_SES_JOIN);
    rfdata->writeU64(SID);
    rfdata->writeSzStr(pass);

    Send_PushData( new SendingData(cServAddress, 0, rfdata, PKT_FLAG_SYSTEM));
}


bool ZNDClient::GetUsers(UserInfoVect &dst)
{
    if ( !cME.IsOnline() )
        return false;

    if ( !(eStatus & FLAGS_USERS_LIST_GET) )
        return false;

    bool res = false;

    if (SDL_LockMutex(eSyncMutex) == 0)
    {
        if (eStatus & FLAGS_USERS_LIST_GET)
        {
            eStatus &= (~FLAGS_USERS_LIST_UPD);
            dst = cUsers;
            res = true;
        }
        SDL_UnlockMutex(eSyncMutex);
    }

    return res;
}


bool ZNDClient::GetUser(UserInfo &dst, const char *name)
{
    if ( !cME.IsOnline() || !(eStatus & FLAGS_USERS_LIST_GET) )
        return false;

    bool res = false;

    if (SDL_LockMutex(eSyncMutex) == 0)
    {
        if (eStatus & FLAGS_USERS_LIST_GET)
        {
            for(UserInfoVect::iterator it = cUsers.begin(); it != cUsers.end(); it++)
            {
                if (strcmp(it->name.c_str(), name) == 0)
                {
                    dst = *it;
                    res = true;
                    break;
                }
            }
        }
        SDL_UnlockMutex(eSyncMutex);
    }

    return res;
}

bool ZNDClient::GetUser(UserInfo &dst, uint64_t _ID)
{
    if ( !cME.IsOnline() || !(eStatus & FLAGS_USERS_LIST_GET) )
        return false;

    bool res = false;

    if (SDL_LockMutex(eSyncMutex) == 0)
    {
        if (eStatus & FLAGS_USERS_LIST_GET)
        {
            for(UserInfoVect::iterator it = cUsers.begin(); it != cUsers.end(); it++)
            {
                if (it->ID == _ID)
                {
                    dst = *it;
                    res = true;
                    break;
                }
            }
        }
        SDL_UnlockMutex(eSyncMutex);
    }

    return res;
}


void ZNDClient::InterprocessUpdate()
{
    uint64_t curTime = ttime.GetTicks();

    if (curTime > cTimeOut)
    {
        if ( !SetEnd(END_TIMEOUT, 0) )
            return;   // an earlier cause of this attempt stands
        threadsEnd = true;

        // why this side gives the connection up: nothing kept it alive within the limit (the host's pings stopped, or
        // packets were lost on the way: the counts say which side dropped what)
        printf("[MP-NET] this computer gives up the connection to the host: %s; last packet from the host %lld ms ago, "
               "last ping %lld ms ago (limit %d ms); received packets dropped here %u, failed sends %u\n",
               cME.status == NetUser::STATUS_CONNECTING ? "no answer to the connection" : "no ping from the host in time",
               cLastHeard ? (long long)(curTime - cLastHeard) : -1LL, cLastPing ? (long long)(curTime - cLastPing) : -1LL,
               cME.status == NetUser::STATUS_CONNECTING ? (int)cConnectWait : (int)TIMEOUT_USER, (unsigned)rxDropped,
               (unsigned)sendFailures);
        fflush(stdout);

        if (cME.status == NetUser::STATUS_CONNECTING)
            Events_Push( new Event(EVENT_CONNERR, ERR_CONN_TIMEOUT) );
        else
            Events_Push( new Event(EVENT_DISCONNECT, ERR_DISCONNECT_TIMEOUT) );

        return;
    }


    // no answer to the join yet: it is sent again (the challenge's echo once it came) every second. After the
    // connection came, the echo goes on until the session and its member list have come too (any of the three can be
    // lost or come in another order; the host answers the echo with all three), for at most TIMEOUT_CONNECT
    if ( curTime >= cConnectSentAt + 1000 && (cME.status == NetUser::STATUS_CONNECTING || JoinIncomplete(curTime)) )
        SendConnect();
    // two ways and no challenge yet after 250 ms: the IPv4 way's first handshake now (not at the next second)
    else if ( cME.status == NetUser::STATUS_CONNECTING && !cHaveCookie && cCand.FallbackDue(curTime) )
        SendConnect(1);
    // the home-network address was released: its first handshake now (not at the next second)
    if ( cME.status == NetUser::STATUS_CONNECTING && !cHaveCookie && cCand.ReleaseDue() )
        SendConnect(cCand.held);

    if (cSessionsMakeRequest && cSessionsReqTimeNext < curTime)
    {
        cSessionsMakeRequest = false;
        cSessionsReqTimeNext = curTime + DELAY_SESS_REQ;

        RequestGamesList();
    }

    PendingCheck(); // Delete timeout packets
    ConfirmQueueCheck();
}

void ZNDClient::SendDisconnect()
{
    if ( cME.IsOnline() )
    {
        Send_Clear();

        RefDataWStream *rfdata = RefDataWStream::create(12);
        rfdata->writeU8(SYS_MSG_DISCONNECT);
        AppendToken(rfdata);
        Send_PushData( new SendingData(cServAddress, 0, rfdata, PKT_FLAG_SYSTEM));
    }
}

void ZNDClient::ShowSession(bool show)
{
    if ( !cME.IsOnline() || !(eStatus & FLAGS_SESSION_JOINED) || !cLeader )
        return;

    RefDataWStream *rfdata = RefDataWStream::create(4);
    rfdata->writeU8(SYS_MSG_SES_SHOW);
    rfdata->writeU8(show ? 1 : 0);
    Send_PushData( new SendingData(cServAddress, 0, rfdata, PKT_FLAG_SYSTEM));
}


void ZNDClient::LeaveSession()
{
    if ( !cME.IsOnline() || !(eStatus & FLAGS_SESSION_JOINED) )
        return;

    RefDataWStream *rfdata = RefDataWStream::create(12);
    rfdata->writeU8(SYS_MSG_SES_LEAVE);
    AppendToken(rfdata);
    Send_PushData( new SendingData(cServAddress, 0, rfdata, PKT_FLAG_SYSTEM));
}

void ZNDClient::CloseSession(uint32_t closeTime)
{
    if ( !cME.IsOnline() || !(eStatus & FLAGS_SESSION_JOINED) || !cLeader )
        return;

    if (closeTime > 60000)
        closeTime = 60000;

    RefDataWStream *rfdata = RefDataWStream::create(8);
    rfdata->writeU8(SYS_MSG_SES_CLOSE);
    rfdata->writeU32(closeTime);
    Send_PushData( new SendingData(cServAddress, 0, rfdata, PKT_FLAG_SYSTEM));
}

void ZNDClient::KickUser(uint64_t _ID)
{
    if ( !cME.IsOnline() || !(eStatus & FLAGS_SESSION_JOINED) || !cLeader )
        return;

    RefDataWStream *rfdata = RefDataWStream::create(16);
    rfdata->writeU8(SYS_MSG_SES_KICK);
    rfdata->writeU64(_ID);
    Send_PushData( new SendingData(cServAddress, 0, rfdata, PKT_FLAG_SYSTEM));
}


void ZNDClient::SendData(uint64_t to, void *data, uint32_t sz, uint8_t flags, uint8_t channel)
{
    if (!data || !sz)
        return;

    RefData *rfdat = USRDataGenData(cME.ID, false, to, data, sz);

    flags &= (PKT_FLAG_GARANT | PKT_FLAG_ASYNC);

    if (channel >= ZNDNET_USER_SCHNLS)
        channel = ZNDNET_USER_SCHNLS - 1;

    SendingData *snd = new SendingData(cServAddress, cME.GetSeq(), rfdat, flags);
    snd->SetChannel(0, channel);

    Send_PushData(snd);
}

void ZNDClient::BroadcastData(void *data, uint32_t sz, uint8_t flags, uint8_t channel)
{
    if (!data || !sz)
        return;

    RefData *rfdat = USRDataGenData(cME.ID, true, cME.sesID, data, sz);

    flags &= (PKT_FLAG_GARANT | PKT_FLAG_ASYNC);

    if (channel >= ZNDNET_USER_SCHNLS)
        channel = ZNDNET_USER_SCHNLS - 1;

    SendingData *snd = new SendingData(cServAddress, cME.GetSeq(), rfdat, flags);
    snd->SetChannel(0, channel);

    Send_PushData(snd);
}

uint64_t ZNDClient::GetMyID()
{
    if ( !cME.IsOnline() )
        return 0;
    return cME.ID;
}

std::string ZNDClient::GetMyName()
{
    if ( !cME.IsOnline() )
        return std::string();
    return cME.name;
}

uint64_t ZNDClient::GetMySesID()
{
    if ( !cME.IsOnline() )
        return 0;
    return cME.sesID;
}


}
