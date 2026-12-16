#ifndef WINDP_H_INCLUDED
#define WINDP_H_INCLUDED

#include <string>
#include "nucleas.h"
#include "network.h"
#include "lstvw.h"
#include "netlib/zndNet.h"
#include "net_join.h"


struct ProviderStruct
{
    std::string name;
    int type;
    //guid or other

    void clear()
    {
        name = "";
        type = 0;
    }
};

struct windp_getNameMsg
{
    std::string name;
    uint8_t id;
};

struct windp_openSessionMsg
{
    const char *name;
    int maxplayers;
};

struct windp_createPlayerMsg
{
    uint32_t flags;
    const char *name;
    uint32_t data1;
    uint32_t data2;
};

struct TDPPlayerData
{
    enum NETPLAYERDATA
    {
        NPD_ITSME     =  (1 << 0),
    };
    
    uint32_t Index;
    std::string name;
    uint32_t flags;
    
    bool IsItMe() const { return (flags & NPD_ITSME) != 0; }
};

struct windp_recvMsg
{
    std::vector<uint8_t> _data;
    void *data;
    uint32_t size;
    uint32_t cast;
    uint32_t msgType;
    std::string senderName;   // display only (two players may share a name)
    uint64_t senderId = 0;    // the connection (network library user id) the event is about: the sender of data, the
                              // player who joined or left. 0 = none. Seats are bound to this (src/net_seats.h).
    uint32_t leaveType = 0;   // RECVMSG_DESTROYPLAYER: the network library's reason (0 = it left, else dropped/kicked)
};

struct windp_arg87
{
    char callSIGN[64];
    bool isHoster;
    bool isClient;
};




class NC_STACK_ypaworld;
class UserData;

void yw_HandleNetMsg(NC_STACK_ypaworld *yw);


void yw_CheckCRCs(NC_STACK_ypaworld *yw);


int yw_DestroyPlayer(NC_STACK_ypaworld *yw, const char *playerName);



class netgamelst: public GuiBase
{
public:
    int field_1CC;
    int field_1D0;
    int field_1D4;
    int field_1D8;
    char field_1DC[64];
    int field_21C;
};

extern netgamelst netgame_wnd;

void sb_0x451034__sub6(NC_STACK_ypaworld *yw);
void ypaworld_func64__sub7__sub5(NC_STACK_ypaworld *yw, TInputState *inpt);




class NC_STACK_windp: public NC_STACK_network
{
public:
    virtual size_t Init(IDVList &stak);
    virtual size_t Deinit();

    virtual size_t SetMode(bool hosting);
    size_t GetMode();
    
    void SetWantedName(const std::string &name);
    std::string GetMyName();
    std::string GetCurrentSessionName();
    
    // Only for client
    bool Connect(const std::string &connString);
    // the same join without waiting here: ConnectBegin starts it (false: refused at once, the refusal is set), then
    // ConnectStep once a frame until it says 1 (joined, as Connect) or -1 (ended: the refusal is set). waitMs: how long
    // the join waits for the host (0: as Connect). ConnectCancel ends a join still waiting.
    bool ProbeJoinSocket();
    void ProbeJoinFrame() { if ( zcli ) zcli->ProbeFrame(); }
    bool ConnectBegin(const std::string &connString, uint32_t waitMs);
    int ConnectStep();
    void ConnectCancel();
    // the port the next Connect / ConnectBegin goes to (an internet invite code's outside port); 0: the game's port
    void SetConnectPort(uint16_t port) { _connPort = port; }
    // the next join's IPv6 address (an invite code's, its port included; null: none; reset by SetMode). A co-op join with
    // one tries it first and the host's IPv4 address (the text given to Connect / ConnectBegin) 250 ms later; an empty
    // text joins over IPv6 only
    void SetConnect6(const ZNDNet::NetAddr *a) { _conn6 = a ? *a : ZNDNet::NetAddr(); }
    // the next co-op join's home-network IPv4 address (an internet invite's, src/invite_code.h; 0: none; reset by SetMode),
    // tried at the game's port once ConnectReleaseHome says this computer is in the host's home (src/netlib/joincand.h).
    // ConnectHomeChosen: the join went that way
    void SetConnectHome(uint32_t ip, bool now = false) { _connHome = ip; _connHomeNow = ip && now; }
    void ConnectReleaseHome() { if ( zcli ) zcli->ReleaseHeld(); }
    bool ConnectHomeChosen() const { return zcli && zcli->HeldChosen(); }
    // the next join's local UDP port (0: any; reset by SetMode): a rejoin starts from the last session's; and the local
    // port the current or last join bound (0: unknown)
    void SetConnectLocalPort(uint16_t port) { _connLocalPort = port; }
    uint16_t ConnectLocalPort() const { return zcli ? zcli->LocalPort() : 0; }

    // Joining without router setup (src/netlib/rendezvous.h), on the current transport's socket (the host's once Host
    // ran, the joiner's once ConnectBegin ran). StunStart asks these servers (looked up already) for this socket's
    // outside address; false: no transport. PunchStart (the host) opens the way to a friend's outside address, one
    // friend per free seat at once: a Punch::Set::StartResult, or -1 with no hosted transport.
    bool StunStart(const std::vector<ZNDNet::Stun::Probe::Server> &servers);
    ZNDNet::Rendezvous::StunView StunNow() const;
    ZNDNet::NetAddr Reply6() const { return zcli ? zcli->Reply6() : ZNDNet::NetAddr(); }
    int PunchStart(uint32_t ip, uint16_t port, uint32_t freeSeats, const ZNDNet::NetAddr &six, const ZNDNet::NetAddr &local);
    void PunchStop();
    ZNDNet::Rendezvous::PunchesView PunchNow() const;
    uint32_t PunchesSeen() const;   // the joiner: punch datagrams that came from its host
    bool IsConnected();
    bool HasLobby();
    bool IsJoined();
    
    
    // Only for host
    bool Host(const std::string &gameName, int playerNum);
    

    virtual size_t EnumSessions(IDVPair *stak);
    virtual size_t GetSessionName(windp_getNameMsg *arg);
    virtual size_t JoinSession(const std::string &stak);
    virtual size_t CreateSession(windp_openSessionMsg *os);
    virtual size_t GetSessionData(IDVPair *stak);
    virtual size_t CloseSession(IDVPair *stak);
    virtual size_t GetSessionStatus();
    virtual size_t SetSessionName(const char *sessName);
    

    virtual size_t CreatePlayer(windp_createPlayerMsg *pl);
    virtual size_t DeletePlayer(const char *playerName);

    virtual bool GetPlayerData(uint32_t index, TDPPlayerData *out) const;
    std::vector<TDPPlayerData> GetPlayersData() const;
    virtual uint32_t GetPlayerCount() const;
    int32_t GetMyIndex() const;
    int32_t GetPlayerIndex(const std::string &name) const;
    std::string GetPlayerName(uint32_t index) const;
    bool IsPlayer(const std::string &name) const;

    bool Send(void *data, size_t dataSize, const std::string &recvID, bool garantee);
    // to one connection by its id (src/net_seats.h); false when it is not connected or nothing was sent
    bool SendTo(uint64_t id, void *data, size_t dataSize, bool garantee);
    bool Broadcast(void *data, size_t dataSize, bool garantee);
    size_t QueueBroadcast(void *data, size_t dataSize, bool garantee);
    
    size_t BroadcastLowLevel(void *data, size_t dataSize, bool garantee);
    size_t SendLowLevel(void *data, size_t dataSize, const std::string &recvID, bool garantee);
    
    bool Recv(windp_recvMsg *recv);
    
    size_t FlushBroadcastBuffer();

    virtual size_t GetCaps(IDVPair *stak);
    virtual size_t LockSession(int *);
    virtual size_t Reset(IDVPair *stak);
    

    virtual bool GetRemoteStart(windp_arg87 *arg);

    // Joining (src/net_join.h). LockSession(&LOCK_FULL) closes the session because every place is taken (a late
    // joiner is told "full"); LockSession(&1) closes it for the start ("already started"); 0 opens it again.
    enum { LOCK_OPEN = 0, LOCK_STARTED = 1, LOCK_FULL = 2 };
    std::string JoinIdent() const { return _joinIdent; }
    // this game's identity as a join sends it (without the co-op capability), also before any transport was set up
    // (src/coop_page_lanfind.h: the version id of games on the home network)
    static std::string LocalIdent();
    // a co-op (shared station) host or joiner: this game's join identity carries the shared capability, and as a
    // host it requires it (src/net_join.h kSharedCap). Ordinary versus: off.
    void SetSharedJoin(bool shared);
    // The join secret (empty: none): as a host only joiners sending the same one are admitted (others are refused with
    // REFUSE_SECRET) while it is required; as a joiner it is sent with the join. Set before Host() / Connect(), after
    // SetMode (every new transport attempt starts without one, and so does a reset). The co-op page sets it: the host's
    // join key and the guest's key from an internet invite code (src/invite_code.h). Never printed.
    void SetJoinSecret(const std::string &secret);
    // of whom the host requires its secret (ZNDNet::ZNDNet::SECRET_*; everyone by default); may change while the host
    // runs (the co-op host's option "Friends outside need the invite code": joiners from outside the home, or nobody)
    void SetJoinSecretRule(int rule);
    // the host: who decides about a home-network joiner without the secret (src/netlib/zndNet.h SetHomeAsk; the co-op
    // page's request box). Kept for every later transport of this driver; nullptr: such a joiner is let in
    void SetHomeAsk(ZNDNet::ZNDNet::HomeAskFn fn);
    // a join under way: the host's player is being asked to let this computer in
    bool JoinAsking() const { return _connPending && zcli && zcon == zcli && zcli->Asking(); }
    // The host's player name: this game's own when hosting; else the first of the session's players (the host
    // lists itself first). Empty when not in a session.
    std::string HostName() const;
    uint8_t LastRefusal() const { return _refusal; }
    // the host's identity for REFUSE_VERSION, the system's error text for REFUSE_SEND_FAILED, else empty
    std::string LastRefusalDetail() const { return _refusalDetail; }
    // hosting: a friend's join refused for another version since the last call (its name and its game's identity)
    bool TakeVersionRefusal(std::string *name, std::string *ident);
    void SetRefusal(uint8_t why, const std::string &detail) { _refusal = why; _refusalDetail = detail; }
    void ClearRefusal() { _refusal = 0; _refusalDetail.clear(); }
    // bytes this game handed to the network library to send, and messages received (all sessions; for the shared
    // station's bandwidth line, src/yw_net.cpp)
    uint64_t BytesHandedOut() const { return _bytesOut; }
    uint64_t PacketsHandedOut() const { return _packetsOut; }
    uint64_t BytesBroadcast() const { return _bytesCast; }   // of BytesHandedOut: sent to every player at once
    // Host: disconnect a player after a short delay (time for a refusal message to arrive first)
    void KickLater(const std::string &name, uint32_t delayMs);
    bool KickPending(const std::string &name);
    uint64_t ConnectionId(const std::string &name) { return GetUserID(name); }   // 0 = no such player connected
    std::string ConnectionName(uint64_t id) { return GetUserName(id); }          // "" = not connected
    bool Connected(uint64_t id) { return id != 0 && !GetUserName(id).empty(); }
    uint64_t MyId() const { return _myID; }
    // the host's connection id: this game's own when hosting; else the first of the session's players (the host lists
    // itself first); 0 when not in a session
    uint64_t HostId() const;
    // Host: disconnect one connection after a short delay (time for a refusal message to arrive first), with the
    // reason it is told on the disconnect (kKick*; 0 none)
    void KickIdLater(uint64_t id, uint32_t delayMs, uint8_t reason = 0);
    // Host: disconnect one connection now (it receives nothing sent after this)
    void KickIdNow(uint64_t id, uint8_t reason = 0);
    // the reason the host gave when it removed this computer from its session (a joiner: the disconnect's byte, see
    // ZNDNet::KickUserWhy); kept through Reset until taken, cleared by the next SetMode. Reasons: kKickStarted (the
    // game had already started: a friend that arrived at GO), kKickHostQuit (the host left: a co-op host closing its
    // session), kKickTimedOut (the host stopped hearing this computer and let it go), kKickFull (refused: no free seat),
    // kKickData (refused: different mission data), kKickRemoved (removed by the host for another reason),
    // kKickReleased + n (left behind, src/coop_flow.h Release n). 0: none given (a versus host's close).
    enum { kKickStarted = 1, kKickHostQuit = 2, kKickTimedOut = 3, kKickFull = 4, kKickData = 5, kKickRemoved = 6,
           kKickReleased = 16 };
    uint8_t TakeKickReason();
    uint8_t PeekKickReason();
    // How a joiner's connection to the host ended. The network library writes the cause before the connection shows as
    // closed; it is taken here whenever the connection is seen closed (IsConnected, the event, Reset), so every screen
    // reads the same record whatever order the events come in. Kept through Reset, cleared by the next SetMode.
    enum EndKind { END_NONE = 0, END_HOST_LEFT, END_LOST, END_TIMED_OUT, END_REMOVED, END_RELEASED, END_REFUSED };
    EndKind Ended();
    uint8_t EndKick() { LatchEnd(); return _endKick; }   // the host's reason with that end (kKick*; 0 none)
    // a joiner whose connection to the host ended because nothing came from the host in time (not closed by the host,
    // not removed by it)
    bool ConnectionLost() { return Ended() == END_LOST; }
    // Host: a co-op host leaving closes its session now and tells every player that the host left (ordinary versus
    // keeps its close)
#ifdef UA_TEST_HOOKS
    void TestHostDeaf();   // test builds, a joiner: nothing from the host is taken from now on
    void TestDeafTo(uint64_t id);   // test builds, a host: nothing from that connection is taken from now on
#endif
    // the session's members as the network library has them this moment (a join whose event is still queued counts)
    std::vector<uint64_t> FreshMemberIds();
    // Host: while `on`, what is sent to "everyone" reaches exactly the listed connections, one by one (a co-op mission:
    // its active players; a friend still joining, or a connection not yet admitted, gets nothing; src/join_run.h). Off
    // (the default, and in every other game): broadcasts as before.
    void SetBroadcastAllow(bool on, const std::vector<uint64_t> &ids) { _castAllowOn = on; _castAllow = ids; }
    bool BroadcastAllows(uint64_t id) const;
    // This computer's IPv4 addresses for others to type ("192.168.1.20, 100.64.0.7"); empty if none is known
    static std::string LocalAddresses();
    static bool NoIPv6();   // IPv6 off for this run (test builds only)
    static bool HostIPv6Open();   // hosting: the IPv6 socket is open (the co-op host listens on IPv6 too)

    virtual size_t GetLocalName(IDVPair *stak);
    virtual void   SetVersion(const std::string &arg);
    virtual size_t GetProvType();

    virtual size_t GetStats(int *);

    NC_STACK_windp() {
        _clear();
        //memset(&wdp_intern, 0, sizeof(wdp_intern));
    };
    virtual ~NC_STACK_windp() {};
    
    virtual const std::string ClassName() const {
        return __ClassName;
    };

    enum
    {
        MSG_T_UNKNOWN = 0,
        MSG_T_PLAYER = 1,
        MSG_T_ALL = 2
    };

    enum
    {
        SESSION_STATUS_NONE = 0,
        SESSION_STATUS_JOINED = 1,
        SESSION_STATUS_HOSTING = 2
    };
    
    enum
    {
        CONF_CONN_WAIT = 5000,
        CONF_USERS_GET_TIME = 1000,
        CONF_SESS_GET_TIME = 1000,
        
        CONF_SEND_SIZE = 1024,
    };

    bool init();
    void deinit();

protected:
    enum
    {
        MAX_PROVIDERS = 2, //64,
    };

    void _clear();
    
    void ReloadUsersList();
    void ReloadSessionsList();
    uint64_t GetUserID(const std::string &name);
    std::string GetUserName(uint64_t id);
    void UpdateOwnPlayerIndex();
    void ApplyJoinIdent();
    void RunPendingKicks();


    //Data
public:
    static constexpr const char * __ClassName = "windp.class";

    ProviderStruct providers[MAX_PROVIDERS];

    int connType;

    ZNDNet::ZNDClient *zcli;
    ZNDNet::ZNDSingle *zhost;
    bool HostSocketOpen() const;   // hosting: the UDP port was bound (false when another program holds it)
    ZNDNet::ZNDNet    *zcon;
    uint16_t _connPort = 0;        // SetConnectPort
    uint16_t _connLocalPort = 0;   // SetConnectLocalPort
    ZNDNet::NetAddr _conn6;        // SetConnect6
    uint32_t _connHome = 0;        // SetConnectHome
    bool _connHomeNow = false;     // ... taking part from the start (a rejoin that went that way before: nothing to decide again)
    uint32_t _connDeadline = 0;    // ConnectBegin: the join waits for the host until then (SDL ticks)
    bool _connPending = false;     // a join begun and not yet joined or ended: its events wait for ConnectStep
    int ConnectLook();             // ConnectStep's one look (it clears _connPending when the join ends)
    bool _hasLobby;
    uint64_t    _myID;
    std::string _myName;
    ZNDNet::UserInfoVect _rawUsers;
    int32_t _myIndex = -1;
    ZNDNet::SessionInfoVect _rawSessions;
    uint32_t _nextUsersGet;
    uint32_t _nextSessionsGet;
    uint64_t _sesID;
    std::string _sesName;
    /*  _DWORD dword1504;
      IDirectPlay3 *dplay3;
      int providerID;
      int connType;
      int num_sessions;
      windp_t2 sessions[64];
      int act_sess;
      windp_t2 own_sess;
      int sess_joined;
      int sess_created;*/
    std::string version_ident;
    std::string _joinIdent;
    std::string _joinSecret;
    int _joinSecretRule = 0;   // ZNDNet::ZNDNet::SECRET_EVERYONE
    ZNDNet::ZNDNet::HomeAskFn _homeAsk = nullptr;
    bool _connAsked = false;   // ConnectLook: the deadline was moved for the host player's answer
    NetJoin::JoinCaps _joinCaps;   // the co-op capability: one transport attempt only, off by default
    uint8_t _refusal = 0;
    uint64_t _bytesOut = 0, _packetsOut = 0, _bytesCast = 0;
    std::string _refusalDetail;
    bool _cliUsed = false;
    struct PendingKick { uint64_t id; uint32_t when; uint8_t reason; };
    std::vector<PendingKick> _pendingKicks;
    std::vector<uint64_t> _castAllow;                              // SetBroadcastAllow
    bool _castAllowOn = false;
    uint8_t _kickReason = 0;
    bool _endLatched = false;
    uint8_t _endCause = 0, _endKick = 0;   // as the network library had them when the end was seen (ZNDClient::END_*)
    void LatchEnd();
    int version_check;
    /*windp_t3 players[4];
    int num_players;*/
    char *norm_block;
    //char *big_block;
    int norm_size;
    /*int big_size;
    int guaranteed;*/
    std::vector<uint8_t> broadcastBuff;
    int broadcastBuff_off = 0;
    
    int guaranteed_md;
    /*nlist recv_list;
    nlist send_list;
    HANDLE mevent;*/
    int debug;
};

#endif // WINDP_H_INCLUDED
