#ifndef ZNDNET_CLIENT_H_INCLUDED
#define ZNDNET_CLIENT_H_INCLUDED

#include <vector>
#include <string>
#include <atomic>

namespace ZNDNet
{

class ZNDClient: public ZNDNet
{
public:
    ZNDClient(const std::string &servstring);

    ~ZNDClient() override { Stop(); CancelProbe(); }   // join the workers before the client fields are destroyed
    // A short-code join needs the outside port before it knows the host.
    // Only the main thread touches the probing socket until StartCandidates takes it.
    bool ProbeSocket(const NetAddr &source6);
    void ProbeFrame();
    void CancelProbe();
    bool Start(const std::string &name, const NetAddr &addr);
    // the same with up to two addresses of one host (an invite code with IPv6 and IPv4): IPv6 first, IPv4 as well from
    // 250 ms on, the first challenge decides (src/netlib/joincand.h). bind6: the local IPv6 address the join leaves from
    // (no family: the system chooses). An IPv6 address without an IPv6 socket here (SetIPv6 off, none opens) is left out
    // hold: an IPv4 address of the host held back until ReleaseHeld (the home-network address of an internet invite)
    bool StartCandidates(const std::string &name, const NetAddr *addrs, int n, const NetAddr &bind6, const NetAddr *hold = nullptr);
    // the held address takes part in the join from now on (src/netlib/joincand.h); HeldChosen: the join took it
    void ReleaseHeld() { cCand.Release(); }
    bool HeldChosen() const { return cCand.held >= 0 && cCand.chosen == cCand.held; }
    int HostFamily() const { return cServAddress.family; }   // the way the join took (4, 6), once connected
    // how long Start's join is sent (once a second) before it counts as unanswered: TIMEOUT_CONNECT, or longer for a join
    // without router setup, which waits for the host's player to paste the reply code (src/coop_page.cpp). Set before
    // Start; 0: TIMEOUT_CONNECT
    void SetConnectWait(uint32_t ms) { cConnectWait = ms ? ms : (uint32_t)TIMEOUT_CONNECT; }
    // the host answered this join with ERR_CONN_ASKING: its player is being asked to let this computer in
    bool Asking() const { return cAsking; }
    // the longest a join waits for that answer: the host's player has 30 s for each request once it is shown, and up
    // to two others may be shown first (src/lan_ask.h kQueueMs)
    static const uint32_t ASK_WAIT = 100000;
    // the local UDP port Start binds (0: any; a port that cannot be bound: any), and the one it bound (0: unknown). A
    // rejoin starts from the last session's port: the routers on the way still know it
    void SetLocalPort(uint16_t port) { cLocalPort = port; }
    uint16_t LocalPort() const { return cBoundPort; }
    NetAddr Reply6() const { return cReply6; }
    uint8_t GetStatus();

    void RequestSessions();

    bool GetSessions(SessionInfoVect &dst);
    void CreateSession(const std::string &name, const std::string &pass, uint32_t max_players);
    void JoinSession(uint64_t SID, const std::string &pass);
    void SendDisconnect();

    void LeaveSession();

    void CloseSession(uint32_t closeTime) override;
    void KickUser(uint64_t _ID) override;

    bool GetUsers(UserInfoVect &dst) override;
    bool GetUser(UserInfo &dst, const char *name) override;
    bool GetUser(UserInfo &dst, uint64_t _ID) override;

    void SendData(uint64_t to, void *data, uint32_t sz, uint8_t flags = 0, uint8_t channel = CHANNEL_USR) override;
    void BroadcastData(void *data, uint32_t sz, uint8_t flags = 0, uint8_t channel = CHANNEL_USR) override;

    void ShowSession(bool show) override;
    
    uint64_t GetMyID() override;
    uint64_t HostID() const { return cHostID; }
    // Why the connection ended: one record per connection attempt (a cause and the host's reason together), written
    // once; the first cause wins and every later one is ignored. It is written before the connection shows as closed
    // (GetStatus() leaves CONNECTED only when the update thread ends), so whoever sees it closed reads its cause with
    // it, whatever the event queue holds. END_TIMEOUT: nothing came from the host in time (this side gave it up);
    // END_CLOSED: the host's disconnect (KickReason() says why, 0 none given); END_REFUSED: the connection was
    // refused; END_NONE: still open, or this side stopped it.
    enum { END_NONE = 0, END_TIMEOUT = 1, END_CLOSED = 2, END_REFUSED = 3 };
    uint8_t EndCause() const { return (uint8_t)(cEnd >> 8); }
    uint8_t KickReason() const { const uint16_t e = cEnd; return (e >> 8) == END_CLOSED ? (uint8_t)(e & 0xff) : 0; }
#ifdef UA_TEST_HOOKS
    void TestDeaf() { cTestDeaf = true; }   // test builds: from now on nothing from the host is taken
#endif   // the reason the host gave when it removed this user (0: none)   // the host's user id from the session join (0: not known)
    std::string GetMyName() override;
    
    uint64_t GetMySesID() override;

protected:

    Pkt *Recv_PreparePacket(InRawPkt *pkt);

    void ProcessSystemPkt(Pkt *pkt);
    void ProcessRegularPkt(Pkt *pkt);
    bool Recv_Accept(Pkt *pkt) { return Recv_TakeRegular(pkt, IPCMP(pkt->addr, cServAddress) ? &cRxSeen : NULL); }

    void SendConnect(int only = -1);   // to every address the join tries now (only >= 0: that candidate alone)
    // connected to a session host whose welcome (the session, the member list) is not all here yet
    bool JoinIncomplete(uint64_t now) const
    {
        const uint32_t both = FLAGS_SESSION_JOINED | FLAGS_USERS_LIST_GET;
        return cME.status == NetUser::STATUS_CONNECTED && !cServHasLobby && cHaveCookie && now < cJoinUntil &&
               (eStatus & both) != both;
    }
    void RequestGamesList();

    void InterprocessUpdate();

    enum { kSessionNameMax = 64 };   // a host's session name, as this side keeps it

    static int _RecvThread(void *data);
    static int _SendThread(void *data);
    static int _UpdateThread(void *data);
// Data
public:

protected:

    std::atomic_uint_fast32_t eStatus;

    NetAddr     cServAddress;
    bool probing = false;
    NetAddr     cReply6;
    JoinCandidates cCand;     // the host's addresses this join tries (the receive thread takes packets from them only)
    bool        cServHasLobby;
    NetUser     cME;
    bool        cLeader;
    std::string cJoinedSessionName;
    std::atomic<uint64_t> cHostID{0};
    std::atomic<uint16_t> cEnd{0};   // the end record: cause << 8 | the host's reason (0: open)
    // the record, once: false when an earlier cause already won
    bool SetEnd(uint8_t cause, uint8_t reason)
    {
        uint16_t open = 0;
        return cEnd.compare_exchange_strong(open, (uint16_t)((cause << 8) | reason));
    }   // the session leader's (host's) user id as the join named it
    // the host's challenge (src/netlib/single.cpp HandleJoin): echoed with the join until the host answers
    bool        cHaveCookie = false;
    uint32_t    cSalt = 0;
    uint64_t    cCookie = 0;
    uint64_t    cConnectSentAt = 0;
    // the join is complete once the connection, the session and its member list have all come; until then (and at
    // most until cJoinUntil) the echo goes on being sent and the host answers with all three again
    uint64_t    cJoinUntil = 0;
    RecvSeen    cRxSeen;   // the host's guaranteed messages already delivered (this connection)
    uint64_t    cTimeOut;
    uint32_t    cConnectWait = TIMEOUT_CONNECT;
    std::atomic<bool> cAsking{false};
    uint64_t    cAskSince = 0;
    uint16_t    cLocalPort = 0, cBoundPort = 0;
    uint64_t    cLastHeard = 0;   // the last packet from the host (update thread)
    uint64_t    cLastPing = 0;    // the host's last ping (it keeps the connection alive)
#ifdef UA_TEST_HOOKS
    std::atomic_bool cTestDeaf{false};
#endif

    SessionInfoVect cSessions;
    uint64_t        cSessionsReqTimeNext;
    std::atomic_bool cSessionsMakeRequest{false};

    UserInfoVect    cUsers;
};

}

#endif
