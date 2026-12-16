#ifndef ZNDNET_SINGLE_H_INCLUDED
#define ZNDNET_SINGLE_H_INCLUDED


namespace ZNDNet
{

class ZNDSingle: public ZNDNet
{
public:
    ZNDSingle(const std::string &servstring);
    ~ZNDSingle();

    bool Start(const std::string &name, uint16_t port, const std::string &sname, uint32_t max_players);
    // counters of what was refused (for the log and tests)
    std::atomic_uint_fast32_t joinsRefused{0};    // join requests refused or not taken
    std::atomic_uint_fast32_t tokenRefused{0};    // packets for a joined player without its session token
    bool SocketOpen() const { return sock != NULL; }   // the port could be bound at Start

    void ShowSession(bool show);
    // Why the session is closed when it is hidden: ERR_CONN_CLOSED (game started, the default) or ERR_CONN_FULL.
    void SetRefuseCode(uint8_t code) { refuseCode = code; }
    // the session's advertised name (what a player joining from now on is told)
    void SetSessionName(const std::string &name);
    void CloseSession(uint32_t closeTime);
    // the session closes now and every member is told why (a co-op host leaving; see single.cpp)
    void CloseSessionNow(uint8_t reason);
    // a co-op host: a user it stops hearing is told so on its disconnect (off: the plain disconnect, as versus)
    void SetReasonedTimeout(bool on) { reasonedTimeout = on; }
    // What this host passes on from one player to the others. Versus (the default): messages up to 64 KB, about
    // 512 KB a second per player. A co-op host (players talk to the host only): broadcasts up to 1 KB (chat), about
    // 16 KB a second per player, and nothing addressed to another player.
    void SetSmallRelay(bool on) { smallRelay = on; }
    std::atomic_uint_fast32_t relayDropped{0};   // messages not passed on (too large or too many)
#ifdef UA_TEST_HOOKS
    // test builds: nothing more is taken from that user (this host stops hearing it, and times it out)
    void TestDeafTo(uint64_t id);
#endif

    void KickUser(uint64_t _ID);
    void KickUserWhy(uint64_t _ID, uint8_t reason);

    bool GetUsers(UserInfoVect &dst);
    bool GetUser(UserInfo &dst, const char *name);
    bool GetUser(UserInfo &dst, uint64_t _ID);

    void SendData(uint64_t to, void *data, uint32_t sz, uint8_t flags = 0, uint8_t channel = CHANNEL_USR);
    void BroadcastData(void *data, uint32_t sz, uint8_t flags = 0, uint8_t channel = CHANNEL_USR);
    
    uint64_t GetMyID();
    std::string GetMyName();
    
    uint64_t GetMySesID();

    // the newest join refused for another version since the last call: the joiner's name and the identity its game sent
    // (the host's page names both; nothing else is kept)
    bool TakeVersionRefusal(std::string *name, std::string *ident);

protected:
    static int _RecvThread(void *data);
    static int _SendThread(void *data);
    static int _UpdateThread(void *data);

    void DisconnectUser(NetUser *usr, uint8_t type, uint8_t reason = 0);

    Pkt *Recv_PreparePacket(InRawPkt *pkt);
    void ProcessSystemPkt(Pkt *pkt);
    void ProcessRegularPkt(Pkt *pkt);
    bool Recv_Accept(Pkt *pkt) { return Recv_TakeRegular(pkt, pkt->user ? &pkt->user->rxSeen : NULL); }

    void InterprocessUpdate();

    // the session's state without the socket and the threads (Start() opens both; tests feed packets themselves)
    void Setup(const std::string &name, const std::string &sname, uint32_t max_players);

    // joining (src/netlib/single.cpp HandleJoin)
    enum { kJoinSecretMax = 64, kUsedCookies = 64 };
    struct JoinReq
    {
        uint32_t salt = 0;
        uint64_t cookie = 0;
        std::string secret, serv, name, ident;
    };
    static bool ParseJoin(const uint8_t *p, size_t n, bool echo, JoinReq *out);
    void HandleJoin(Pkt *pkt);
    void SendChallenge(const NetAddr &addr, size_t reqLen);
    bool CookieUsed(const NetAddr &addr, uint32_t salt);
    int CookieSlot();
    void CookieUse(int slot, const NetAddr &addr, uint32_t salt);
    void SendWelcome(NetUser *usr);
    void TokenRefused(Pkt *pkt);
    void PublishKnown();   // the receive thread's copy of the joined addresses
    // the receive thread's first look at a packet (S7): from a joined address it is queued; from any other address only a
    // packet of a kind and size this host answers before a join (PreJoinShape), at most ZNDNET_UNKNOWN_PER_SEC a second
    // per IP address, and only while the queue is less than half full (the other half is kept for the players). False:
    // dropped here.
    bool RecvFilter(const NetAddr &addr, const uint8_t *data, size_t len, uint64_t nowMs);
    void RecvTake(const UDPpacket *p, const NetAddr &from, const NetAddr &local);   // filtered, then queued
    // a packet read from the IPv6 socket: dropped when its sender can never be a player (PeerAllowed: unspecified,
    // multicast, an IPv4 address inside IPv6, NAT64; release: documentation), else as RecvTake after the rendezvous
    void RecvTake6(const UDPpacket *p, const NetAddr &from, const NetAddr &local);
    // what a host takes from an address that holds no connection: a handshake or a join echo of a size a join can have,
    // or a reasoned disconnect's receipt (its connection id and token); nothing else is queued for it
    static bool PreJoinShape(const uint8_t *data, size_t len);
    // the answers before a join (challenges, refusals) take this budget, shared by all addresses: a flood from many
    // addresses cannot queue answers without bound (a joiner whose answer was held sends again within a second)
    bool PreJoinReply();

    void UserToSession(NetUser *usr, NetSession *ses);

    void CloseSession();

// Data
public:

protected:
    NetUser     ME;
    NetUsersPack users;

    NetSession  session;

    std::atomic_uint_fast32_t eStatus;
    std::atomic_uint_fast8_t refuseCode{0};

    // a user removed with a reason: its disconnect (with the reason) is sent again for a short time, bound to that user's
    // id and address, independently of the freed slot (a short outage cannot cost the player the reason)
    struct Reasoned
    {
        uint64_t id = 0;
        uint64_t token = 0;   // the removed connection's: its acknowledgement carries it
        NetAddr addr;
        uint8_t reason = 0;
        uint64_t until = 0, next = 0;
    };
    std::vector<Reasoned> reasoned;
    std::atomic_bool closing{false};   // CloseSessionNow ran: nobody is admitted any more
    std::atomic_bool reasonedTimeout{false};
    std::atomic_bool smallRelay{false};
    bool RelayAllowed(NetUser *from, uint32_t sz);

    Secure::CookieKey cookieKey;   // new at every Start(): no cookie of an earlier session is good
    struct UsedCookie
    {
        NetAddr addr;
        uint32_t salt = 0;
        uint64_t until = 0;
    };
    UsedCookie usedCookies[kUsedCookies];
    uint32_t usedNext = 0;
    Secure::IpRate admitRate;      // admissions per IP address (IPv6: per /64) (update thread)
    Secure::IpRate admitRate48;    // ... per IPv6 /48
    Secure::IpRate unknownRate;    // packets from addresses that hold no connection (receive thread)
    Secure::IpRate unknownRate48;  // ... per IPv6 /48
    bool AdmitAllow(const NetAddr &a);   // one more admission (or wrong key) from a's IP: within both bounds
    Secure::Budget prejoinReplies; // answers to them (update thread)
    uint32_t prejoinHeld = 0;      // ... held for want of it
    SDL_mutex *knownMutex = NULL;
    SDL_mutex *refusedMutex = NULL;
    std::string refusedName, refusedIdent;   // (refusedMutex) the last version refusal, until taken
    bool refusedNew = false;
    std::vector<NetAddr> known;  // the joined addresses, as the update thread last published them (knownMutex)
    std::atomic_uint_fast32_t unknownDropped{0};
    Secure::LogLimit logRefused, logAdmit, logToken, logRelay;
#ifdef UA_TEST_HOOKS
    std::atomic<uint64_t> testDeafKey{0};   // AddrPortKey of the connection nothing more is taken from (0: none)
#endif
};

}

#endif
