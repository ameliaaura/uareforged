#ifndef ZNDNET_H_INCLUDED
#define ZNDNET_H_INCLUDED

#include <SDL2/SDL_thread.h>
#include <SDL2/SDL_mutex.h>
#include <SDL2/SDL_net.h>
#include <list>
#include <string>
#include <deque>
#include <atomic>
#include <unordered_map>
#include <vector>


#define ZNDNET_BUFF_SIZE     4096
#define ZNDNET_USERS_MAX      1024
#define ZNDNET_SES_USERS_MAX  (ZNDNET_USERS_MAX / 4)
#define ZNDNET_USER_NAME_MAX 20
#define ZNDNET_MAX_MTU       1400
#define ZNDNET_PKT_UDPSZ     8
#define ZNDNET_PKT_MAXSZ     (ZNDNET_MAX_MTU - ZNDNET_PKT_UDPSZ)
// IPv6 routers never split a packet, and a lost "packet too big" answer leaves a silent black hole; 1280 bytes is the
// size every IPv6 path must carry. So a datagram to an IPv6 peer holds at most 1280 - 40 (IPv6) - 8 (UDP) bytes: only
// multipart pieces get smaller (every receiver takes any piece size)
#define ZNDNET_PKT_MAXSZ6    (1280 - 40 - ZNDNET_PKT_UDPSZ)
#define ZNDNET_USER_SCHNLS   2          // Minimum 2 (0 - always system synced, 1+ user channels)
#define ZNDNET_SYNC_CHANNELS (ZNDNET_USERS_MAX * ZNDNET_USER_SCHNLS)

// Bounds on what a peer can make this side hold (game traffic: the largest message is a full update, ~33 KB)
#define ZNDNET_MAX_ASSEMBLY  (256 * 1024)  // largest multipart message accepted
#define ZNDNET_MAX_PENDING   64            // multipart messages being assembled at once
#define ZNDNET_MAX_PENDING_ADDR 8          // ... of them from one address (its oldest goes first)
#define ZNDNET_MAX_PENDING_ADDR_BYTES (1024 * 1024)   // their full sizes together, from one address
#define ZNDNET_MAX_PENDING_BYTES (8 * 1024 * 1024)    // their full sizes together, from everyone
#define ZNDNET_MAX_PARTS     512           // out-of-order parts kept for one message
#define ZNDNET_MAX_CONFIRM_ADDR 256       // guaranteed sends to one address waiting for their receipt
#define ZNDNET_MAX_RAWQ      4096          // received packets waiting for the update thread
#define ZNDNET_MAX_LIST      256           // entries in a received session or user list
// "One IP address" below: an IPv4 address, or an IPv6 /64 (one home network; an attacker holds a whole one). IPv6
// also has a second, wider bound per /48 (65,536 /64s), so many /64s of one network cannot step around the first.
#define ZNDNET_MAX_PER_IP    4             // connections from one IP address (several players behind one home router)
#define ZNDNET_ADMIT_PER_MIN 12            // admissions per IP address and minute, after a burst of ...
#define ZNDNET_ADMIT_BURST   8
#define ZNDNET_ADMIT_PER_MIN_48 24         // ... and per IPv6 /48
#define ZNDNET_ADMIT_BURST_48   16
#define ZNDNET_UNKNOWN_PER_SEC 20          // packets a second from one IP address that holds no connection, after ...
#define ZNDNET_UNKNOWN_BURST 40
#define ZNDNET_UNKNOWN_PER_SEC_48 60       // ... and per IPv6 /48
#define ZNDNET_UNKNOWN_BURST_48 120
#define ZNDNET_PREJOIN_REPLY_PER_SEC 200   // answers a second (challenges, refusals) to addresses that hold no connection,
#define ZNDNET_PREJOIN_REPLY_BURST 400     // from all of them together, after a burst of ...

#define ZNDNET_TUNE_MAXDELAY 10
#define ZNDNET_TUNE_MAXPKTS    16     // Maximum packets that will be polled at once
#define ZNDNET_TUNE_SEND_DELAY   1      // millisecond
#define ZNDNET_TUNE_SEND_MAXDATA 13107  // how many bytes can be sent before force delay (13107 ~bytes per 1ms on 100Mbit/s)
// High load
//#define ZNDNET_TUNE_RECV_PKTS    64
//#define ZNDNET_TUNE_SEND_DELAY   0
//#define ZNDNET_TUNE_SEND_MAXDATA 131070

#include "errcode.h"
#include "types.h"
#include "tick.h"
#include "events.h"
#include "addrseq.h"
#include "sendstorage.h"
#include "netuser.h"
#include "netsession.h"
#include "inpacket.h"
#include "utils.h"
#include "netsecure.h"
#include "rendezvous.h"
#include "udppin.h"
#include "udpio.h"
#include "joincand.h"




namespace ZNDNet
{

enum MODE
{
    MODE_UNKNOWN,
    MODE_SERVER,
    MODE_CLIENT,
    MODE_SINGLE
};

// Client flags
enum
{
    FLAGS_SESSIONS_LIST_GET = 0x1,
    FLAGS_SESSIONS_LIST_UPD = 0x2,
    FLAGS_USERS_LIST_GET    = 0x4,
    FLAGS_USERS_LIST_UPD    = 0x8,
    FLAGS_SESSION_JOINED    = 0x10,
};

// PACKETS
enum
{
    // user<->server manipulations
    SYS_MSG_HANDSHAKE    = 1,
    SYS_MSG_CONNECTED    = 2,
    SYS_MSG_DISCONNECT   = 3,
    SYS_MSG_PING         = 5,
    SYS_MSG_DELIVERED    = 7,
    SYS_MSG_RETRY        = 8,
    SYS_MSG_CHALLENGE    = 0x0B, //Host->User: prove you receive here (salt, cookie); nothing is kept for the sender
    SYS_MSG_JOIN         = 0x0C, //User->Host: the challenge's echo with the join secret and the handshake's fields
    SYS_MSG_LIST_GAMES   = 0x30,
    SYS_MSG_SES_JOIN     = 0x40, //Server->User if joined (or create). User->Server for request for join
    SYS_MSG_SES_LEAVE    = 0x41, //User->Server request. Server->User kick/disconnect
    SYS_MSG_SES_LEAD     = 0x42, //Server->User
    SYS_MSG_SES_CREATE   = 0x43, //User->Server
    SYS_MSG_SES_SHOW     = 0x44, //User->Server
    SYS_MSG_SES_KICK     = 0x45, //User->Server
    SYS_MSG_SES_CLOSE    = 0x46, //User->Server, Server->User
    SYS_MSG_SES_ERR      = 0x4F,
    SYS_MSG_CONNERR      = 0x81,

    // server->user big answers, user<->user info/manipulations
    USR_MSG_DATA          = 0x10,
    USR_MSG_LIST_GAMES    = 0x30, //Server->User
    USR_MSG_SES_USERJOIN  = 0x40, //Broadcasting Server->[users]
    USR_MSG_SES_USERLEAVE = 0x41, //Broadcasting Server->[users]
    USR_MSG_SES_USERLIST  = 0x42, //Server->User (list users in session)
};






class ZNDNet
{
// Methods
public:
    virtual ~ZNDNet();

    Event *Events_Pop();
    void   Events_ClearByType(uint32_t type);
    void   Events_Clear();
    Event *Events_PeekByType(uint32_t type);
    Event *Events_WaitForMsg(uint32_t type, uint32_t time = 0);
    Event *Events_PopSystem(); // Without data events

    void   Stop(); // Don't call it from internal threads!

    virtual void ShowSession(bool show) = 0;
    virtual void CloseSession(uint32_t closeTime) = 0;

    virtual void KickUser(uint64_t _ID) = 0;
    // the same, and the user is told why: `reason` (nonzero) rides on the disconnect packet, which is sent after the
    // user's queued sends are cleared, so it survives the removal (co-op: a friend refused at GO, a player left behind)
    virtual void KickUserWhy(uint64_t _ID, uint8_t reason) { (void)reason; KickUser(_ID); }

    virtual bool GetUsers(UserInfoVect &dst) = 0;
    virtual bool GetUser(UserInfo &dst, const char *name) = 0;
    virtual bool GetUser(UserInfo &dst, uint64_t _ID) = 0;

    virtual void SendData(uint64_t to, void *data, uint32_t sz, uint8_t flags = 0, uint8_t channel = CHANNEL_USR) = 0;
    virtual void BroadcastData(void *data, uint32_t sz, uint8_t flags = 0, uint8_t channel = CHANNEL_USR) = 0;
    
    virtual uint64_t GetMyID() {return 0;};
    virtual std::string GetMyName() {return std::string();};
    
    virtual uint64_t GetMySesID() {return 0;};


    bool SessionCheckName(const std::string &name);
    bool SessionCheckPswd(const std::string &pswd);

    // Join identity: a client sends it with its handshake; a session host compares it with its own through the
    // join check (when set) and refuses with a reason (ERR_CONN_*) instead of staying silent. Set before Start().
    // The check returns 0 to accept, else an ERR_CONN_* code. Without a check: closed -> ERR_CONN_CLOSED,
    // no slot -> ERR_CONN_FULL, identities are not compared.
    typedef uint8_t (*JoinCheckFn)(const std::string &hostIdent, const std::string &guestIdent, bool open, bool hasSlot);
    void SetJoinIdent(const std::string &ident) { joinIdent = ident; }
    // The join secret: a host with one admits only joiners that send the same (others are refused with
    // ERR_CONN_SECRET); a client sends its own with its join. Empty: none. At most 64 bytes. Set before Start().
    void SetJoinSecret(const std::string &secret) { joinSecret = secret.substr(0, 64); }
    // Of whom a host with a join secret requires it: everyone (the default), only joiners whose source address is outside
    // the home (Secure::HomeSource), or nobody. Unlike the secret itself this may change while the host runs (the network
    // thread reads it at each join): the co-op host's option "Friends outside need the invite code" (src/coop_page.cpp).
    // A joiner that supplies a secret must supply the right one under every rule: a home source with a wrong secret is
    // refused too (another game's key, from another home with the same private numbers or an earlier game's invite).
    enum { SECRET_EVERYONE = 0, SECRET_OUTSIDE = 1, SECRET_NOBODY = 2 };
    void SetJoinSecretRule(int rule) { joinSecretRule = rule; }
    // A joiner from the home network (not OutsideSource) that sends no secret: with a decider set, the game decides,
    // whatever the secret rule (SECRET_EVERYONE refuses it before; SECRET_OUTSIDE and SECRET_NOBODY hand it over: the
    // rule is about outside sources). The network thread calls it after the joiner has shown it receives at its
    // address, with seat false: LET_IN: admission goes on; REFUSE: refused as a missing secret is (ERR_CONN_SECRET);
    // ASKING: the host's player is being asked, the joiner is told so (ERR_CONN_ASKING) and its next join asks again;
    // DENIED: the player said no or did not answer (ERR_CONN_DENIED). Then, right before the seat is given, once more
    // with seat true: LET_IN uses up the game's grant, anything else gives no seat. A refusal here never counts against
    // the address's admissions. A name already seated is refused (ERR_CONN_NAME), never renamed. Without a decider such
    // a joiner is let in as before. May be set while the host runs.
    enum { HOME_LET_IN = 0, HOME_REFUSE = 1, HOME_ASKING = 2, HOME_DENIED = 3 };
    typedef int (*HomeAskFn)(const NetAddr &from, const std::string &name, bool seat);
    void SetHomeAsk(HomeAskFn fn) { homeAsk = fn; }
    // test builds only (src/windp.cpp, UA_TEST_HOOKS): loopback joiners count as outside the home, so a scripted run on
    // one computer can show an outside joiner
    void SetLoopbackOutside(bool on) { loopbackOutside = on; }
    // IPv6: what counts as home besides loopback, link-local and unique-local sources (Addr6::HomeSource): the host's
    // own networks (the /64 of each global address it has: RateKey64), so a friend on the same home network who comes
    // over global IPv6 is at home, as on IPv4. At most 16. Set before Start()
    void SetHomeNets6(const std::vector<uint64_t> &nets)
    {
        homeNets6.assign(nets.begin(), nets.begin() + (nets.size() > 16 ? 16 : nets.size()));
    }
    // a joiner's source outside the home (it needs the join key under SECRET_OUTSIDE)
    bool OutsideSource(const NetAddr &a) const;
    // A datagram for another part of the game that arrives on a host's socket: a question from the home network to a
    // co-op host (src/lan_find_net.h, games on your home network). Set once by the game; a host's receive thread calls
    // it for each IPv4 datagram that begins with 0x55 and is no STUN answer or punch (the transport's own packets never
    // begin with 0x55: their first byte is a flags byte, src/netlib/types.h). True: taken, never passed on; answerLen > 0:
    // that many bytes of `answer` (never more than the datagram that came) go back to the sender from this socket.
    typedef bool (*ForeignTapFn)(uint32_t srcIp, uint16_t srcPort, const uint8_t *data, size_t len, uint8_t *answer, size_t *answerLen);
    static void SetForeignTap(ForeignTapFn fn) { foreignTap = fn; }
    void SetJoinCheck(JoinCheckFn fn) { joinCheck = fn; }

    // Joining without router setup (src/netlib/rendezvous.h): STUN requests and punch datagrams from this transport's own
    // socket. The game's main thread starts them and reads their state here; the threads below do the rest.
    Rendezvous rendezvous;
    uint64_t Ticks() { return ttime.GetTicks(); }   // the transport's clock (the rendezvous runs on it)

    // IPv6 beside IPv4 (src/netlib/udpio.h UdpIo6): a host opens an IPv6 socket on its port as well, a guest one when
    // its host has an IPv6 address. Off (the default): IPv4 alone, exactly as before. Set before Start()
    void SetIPv6(bool on) { wantIPv6 = on; }
    bool IPv6Open() const { return sock6.Opened(); }
    // the largest datagram payload to this peer (IPv6: ZNDNET_PKT_MAXSZ6)
    static uint32_t PktMax(const NetAddr &a) { return a.Is6() ? ZNDNET_PKT_MAXSZ6 : ZNDNET_PKT_MAXSZ; }

    // Sends the operating system refused (e.g. "No route to host" when the system blocks local network access).
    uint32_t SendFailures() const { return sendFailures; }
    int LastSendErrno() const { return lastSendErrno; }   // (of the last refused IPv4 send)
    // A join that got no answer: true when the system refused the sends that mattered (any IPv4 send, or the IPv6
    // ones when nothing went by IPv4; src/netlib/joincand.h JoinSendsRefused), and the system's text for that refusal
    bool SendsRefused() const;
    std::string SendRefusalText() const;

protected:
    ZNDNet(const std::string &servstring);

    //For receive thread
    void Recv_PushInRaw(InRawPkt *inpkt);
    InRawPkt *Recv_PopInRaw();
    void Recv_Clear();

    //For sending thread
    void Send_PushData(SendingData *data);
    void Send_RetryData(SendingData *data, size_t from = 0, size_t to = 0, bool decr = true);
    SendingList::iterator Send_TakeNew();   // with sendModifyMutex held: new data moved to sendWork (its first, or end)
    void Send_Clear(const NetAddr &addr);
    void Send_Clear();

    void ConfirmQueueCheck();
    void ConfirmReceive(AddrSeq _seq);
    void PendingCheck();
    void ConfirmRetry(AddrSeq _seq, uint32_t from, uint32_t to);

    void Confirm_Clear(const NetAddr &addr);
    void Confirm_Clear();
    void Pending_Clear(const NetAddr &addr);
    void Pending_Clear();
    // a part of a multipart message: its message is found or started (within the bounds above) and fed. Returns the
    // message when this part completed it (taken out of the pending list), else NULL; the part is always consumed.
    InPartedPkt *Pending_Feed(InRawPkt *pkt);

    RefData *USRDataGenData(uint64_t from, bool cast, uint64_t to, void *data, uint32_t sz);

    void SendDelivered(uint32_t _seqid, const NetAddr &addr);
    // a received regular packet: a guaranteed one is acknowledged (every copy: the sender stops sending it again), and
    // the result says whether it goes on to the game. False for a copy of a guaranteed message this connection already
    // delivered (`seen`: the connection's record; NULL: none kept)
    bool Recv_TakeRegular(Pkt *pkt, RecvSeen *seen);
    void SendRetry(uint32_t _seqid, const NetAddr &addr, uint32_t nextOff, uint32_t upto);

    // token: nonzero on a client's data packets to its host (PKT_FLAG_TOKEN)
    static uint8_t PrepareOutPacket(SendingData &dat, UDPpacket &out, uint64_t token = 0);


    void SrvSendConnected(NetUser *usr, bool multisession);
    void SrvSendConnErr(const NetAddr &addr, uint8_t type);
    void SrvSendConnErrIdent(const NetAddr &addr);
    void NoteSendResult(int sent, const NetAddr &to);

    // every datagram this side sends (the host's answers from the local address the peer's packets came to; see
    // src/netlib/udppin.h). Without UdpIo attached (every client, a host where it is not possible) SDL_net sends as before
    int SockSend(UDPpacket *pkt, const NetAddr &to);
    // a packet that passed its checks came from addr to the local address local: answers to addr leave from there
    void PinNote(const NetAddr &addr, const NetAddr &local, bool joined);
    void PinRelease(const NetAddr &addr);
    NetAddr PinFind(const NetAddr &addr);
    UdpIo       sockIo;
    UdpIo6      sock6;         // the IPv6 socket (not open: IPv4 alone)
    bool        wantIPv6 = false;
    int SockSendNow(UDPpacket *pkt, const NetAddr &to);   // by the address's family, from its pinned local address
    LocalPins   pins;          // (under pinMutex)
    SDL_mutex  *pinMutex;
#ifdef UA_TEST_HOOKS
public:
    // test builds: every datagram this side sends once joined leaves this many ms late (a slow link; UA_TEST_SEND_DELAY_MS
    // on a guest; the join itself is not slowed, its time limit is the plain join's)
    std::atomic<uint32_t> testSendDelayMs{0};
    // test builds: nothing that comes in over IPv6 is taken (UA_TEST_V6_DEAF on a host: a firewall that drops IPv6)
    std::atomic<bool> testV6Deaf{false};
    void SockFlushDelayed(bool all = false);   // the late datagrams now due (called by each send and by the update thread;
                                               // all: every one still held, as the socket closes)
protected:
    struct Delayed { uint64_t due; NetAddr to; std::vector<uint8_t> bytes; };
    std::deque<Delayed> delayed;   // (under pinMutex)
#endif
    // the receive threads: a datagram the rendezvous takes (a STUN answer, a punch) goes no further
    // IPv4 includes STUN. IPv6 has the same reply packet, with no address lookup.
    bool RendezvousTap(const NetAddr &from, const UDPpacket *p)
    {
        if ( from.Is6() )
            return rendezvous.Tap6(from, p->data, (size_t)p->len);
        return from.Is4() && rendezvous.Tap(from.V4Number(), from.Port(), p->data, (size_t)p->len);
    }
    // SDL_net's port (network byte order: the first byte is the high one) as a number
    static uint16_t HostOrderPort(const IPaddress &a)
    {
        const uint8_t *b = (const uint8_t *)&a.port;
        return (uint16_t)(b[0] << 8 | b[1]);
    }
    // the receive threads: a datagram the game's foreign tap takes (see SetForeignTap) goes no further
    static std::atomic<ForeignTapFn> foreignTap;
    bool ForeignTake(const NetAddr &from, const UDPpacket *p);
    // the update threads: the rendezvous's datagrams due now, sent from this transport's socket
    void RendezvousSend();

    void SrvSendSessionJoin(NetUser *usr, NetSession *ses, bool leader);

    void SrvSessionBroadcast(NetSession *ses, RefData *dat, uint8_t flags, uint8_t chnl = 0, NetUser *from = NULL);

    RefData *SrvDataGenUserJoin(NetUser *usr);
    RefData *SrvDataGenUserList(NetSession *ses);
    RefData *SrvDataGenUserLeave(NetUser *usr, uint8_t type);

    void SrvSendPing(NetUser *usr);
    void SrvSendDisconnect(NetUser *usr, uint8_t reason = 0);
    void SrvSendDisconnectTo(const NetAddr &addr, uint8_t reason, uint64_t id);   // one more copy of a reasoned disconnect


    uint64_t GenerateID();
    void CorrectName(std::string &_name);
    SendingData *MkSendingData(NetUser *usr, RefData *data, uint8_t flags, uint32_t chnl = 0);

// Events
    void Events_Push(Event *evnt);

// Data
public:

protected:
    int         mode;
    std::string servString;
    std::string joinIdent;
    std::string joinSecret;
    std::atomic<int> joinSecretRule{SECRET_EVERYONE};
    std::atomic<bool> loopbackOutside{false};
    std::vector<uint64_t> homeNets6;
    JoinCheckFn joinCheck = nullptr;
    std::atomic<HomeAskFn> homeAsk{nullptr};
    // a client's session token from its host (0 until connected): it ends every system packet the client sends
    std::atomic<uint64_t> sysToken{0};
    void AppendToken(RefDataWStream *d) { const uint64_t t = sysToken; if ( t ) d->writeU64(t); }
    std::atomic_uint_fast32_t sendFailures{0};
    std::atomic_uint_fast32_t sendFailures4{0}, sendFailures6{0}, sendsDone4{0};
    std::atomic_int lastSendErr6{0};
public:
    std::atomic_uint_fast32_t rxDropped{0};   // received packets dropped by the bounds above
    std::atomic_uint_fast32_t eventsDropped{0};
    std::atomic_uint_fast32_t rxRepeats{0};   // copies of guaranteed messages already delivered (acknowledged, not passed on)   // data events dropped because the game's queue was full (Events_Push)

protected:
    std::atomic_int lastSendErrno{0};
    Secure::LogLimit logEvents;   // (under eEventMutex)
    UDPsocket   sock = nullptr;


    bool StartThreads(SDL_ThreadFunction receive, SDL_ThreadFunction send, SDL_ThreadFunction update);
    std::atomic_bool threadsEnd; // the threads end (set by any thread, read by every one)
    // In Raw packets
    SDL_Thread   *recvThread;

    InRawList   recvPktList;
    SDL_mutex  *recvPktListMutex;
    ////

    // Sending packets
    SDL_Thread   *sendThread;

    SendingList   sendPktList;      // new data to send: appended under sendPktListMutex by any thread
    SDL_mutex  *sendPktListMutex;
    SendingList   sendWork;         // the send thread's list: walked and changed only under sendModifyMutex

    SendingList   confirmQueue;
    SDL_mutex  *confirmQueueMutex;

    SDL_mutex  *sendModifyMutex; //Massive list changes, stop send iterations.

    ////

    SDL_Thread *updateThread;


    PartedList  pendingPkt;

    Tick64       ttime;




// External sync
    SDL_mutex  *eSyncMutex;

    EventList eEventList;
    int32_t eEventDataSize;
    SDL_mutex  *eEventMutex;
    std::atomic_uint_fast32_t eEventWaitLock;
    std::atomic_uint_fast32_t eEventNextID;

};

}

#include "client.h"
#include "single.h"

#endif // ZNDNET_H_INCLUDED
