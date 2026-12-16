#ifndef  YWNET_H_INCLUDED
#define YWNET_H_INCLUDED

#include <set>
#include "yw.h"
#include "net_shared.h"
#include "shared_play.h"
#include "net_msgcheck.h"
#include <vector>


enum RECVMSG
{
    RECVMSG_NONE   = 0,
    RECVMSG_NORMAL = 1,
    RECVMSG_CREATEPLAYER = 2,
    RECVMSG_DESTROYPLAYER = 3,
    RECVMSG_HOST = 4,
    RECVMSG_SYSUNK = 5,
    RECVMSG_SETSESSIONDESC = 6
};

enum UAMSG
{
    UAMSG_BASE = 1000,
    UAMSG_LOAD = UAMSG_BASE,
    UAMSG_NEWVHCL = UAMSG_BASE + 1,
    UAMSG_DESTROYVHCL = UAMSG_BASE + 2,
    UAMSG_NEWLEADER = UAMSG_BASE + 3,
    UAMSG_NEWWEAPON = UAMSG_BASE + 4,
    UAMSG_SETSTATE = UAMSG_BASE + 5,
    UAMSG_VHCLDATA_I = UAMSG_BASE + 6,
    UAMSG_VHCLDATA_E = UAMSG_BASE + 7,

    UAMSG_DEAD = UAMSG_BASE + 9,
    UAMSG_VHCLENERGY = UAMSG_BASE + 10,
    UAMSG_SECTORENERGY = UAMSG_BASE + 11,
    UAMSG_STARTBUILD = UAMSG_BASE + 12,
    UAMSG_BUILDINGVHCL = UAMSG_BASE + 13,
    UAMSG_VIEWER = UAMSG_BASE + 14,
    UAMSG_SYNCGM = UAMSG_BASE + 15,
    UAMSG_HOSTDIE = UAMSG_BASE + 16,
    // +17 DEBUG
    UAMSG_MESSAGE = UAMSG_BASE + 18,
    UAMSG_KICK = UAMSG_BASE + 19,
    UAMSG_UPGRADE = UAMSG_BASE + 20,
    UAMSG_FRACTION = UAMSG_BASE + 21,
    UAMSG_WELCOME = UAMSG_BASE + 22,
    UAMSG_READY = UAMSG_BASE + 23,
    UAMSG_REQUPDATE = UAMSG_BASE + 24,
    UAMSG_UPDATE = UAMSG_BASE + 25,
    UAMSG_IMPULSE = UAMSG_BASE + 26,
    UAMSG_LOGMSG = UAMSG_BASE + 27,
    UAMSG_REORDER = UAMSG_BASE + 28,
    UAMSG_LOBBYINIT = UAMSG_BASE + 29,
    UAMSG_STARTPLASMA = UAMSG_BASE + 30,
    UAMSG_ENDPLASMA = UAMSG_BASE + 31,
    // +32 SET VP
    UAMSG_STARTBEAM = UAMSG_BASE + 33,
    UAMSG_ENDBEAM = UAMSG_BASE + 34,
    UAMSG_EXIT = UAMSG_BASE + 35,
    UAMSG_SETLEVEL = UAMSG_BASE + 36,
    UAMSG_CRC = UAMSG_BASE + 37,
    UAMSG_REQPING = UAMSG_BASE + 38,
    UAMSG_PONG = UAMSG_BASE + 39,
    UAMSG_STARTPROBLEM = UAMSG_BASE + 40,
    UAMSG_ENDPROBLEM = UAMSG_BASE + 41,
    //UAMSG_CD = UAMSG_BASE + 42,
    UAMSG_SCORE = UAMSG_BASE + 43,
    // protocol 2 (src/net_join.h)
    UAMSG_REFUSE = UAMSG_BASE + 44,  // host -> a player in the lobby: you cannot play in this game (reason)
    UAMSG_DIGEST = UAMSG_BASE + 45,  // every player, every 10 s of mission: what this machine sees (state summary)
    // +46..+49 the shared station's play together (src/shared_play.h): known only in a shared session
    UAMSG_GORDER = UAMSG_BASE + 46,     // guest -> host: one order record (src/remote_orders.h)
    UAMSG_GRESULT = UAMSG_BASE + 47,    // host -> guest: the order's result
    UAMSG_LEASE = UAMSG_BASE + 48,      // both: the drive lease (ask, leave, grant, refuse, end), the mission number, end confirmation
    UAMSG_LEASESTATE = UAMSG_BASE + 49, // guest -> host: the leased vehicle's state and shots
    UAMSG_SHARED = UAMSG_BASE + 50,  // shared station (src/net_shared.h), host -> guests: the station's pools, a building, the end
    UAMSG_SHAREDCELLS = UAMSG_BASE + 51, // shared station, host -> guests: sector owners and building health (changed + sweep)
    UAMSG_SHAREDCMDS = UAMSG_BASE + 52,  // shared station, host -> a guest: full command ids after a station's full update
    UAMSG_COOP_CONTROL = UAMSG_BASE + 53 // shared station only: the co-op control channel (src/coop_control.h: a kind, a
                                         // version and an exact payload length behind the session's envelope)
};

struct uamessage_base
{
    uint32_t msgID = 0;
    uint32_t tstamp = 0;
    uint32_t msgCnt = 0;
    uint8_t owner = 0;
    uint8_t p[3] = {0};
};

struct uamessage_load : uamessage_base
{
    uint32_t level = 0;
};

struct uamessage_newVhcl : uamessage_base
{
    vec3d pos;
    uint32_t parent = 0;
    uint32_t id = 0;
    uint32_t commandID = 0;
    uint8_t kind = 0;
    uint8_t type = 0;
    uint8_t np[2] = {0};
};

struct uamessage_destroyVhcl : uamessage_base
{
    uint32_t id = 0;
    uint8_t type = 0;
    uint8_t dp[3] = {0};
};

struct uamessage_newLeader : uamessage_base
{
    uint32_t id = 0;
    uint32_t newLeader = 0;
};

struct uamessage_newWeapon : uamessage_base
{
    vec3d pos;
    uint32_t id = 0;
    uint32_t launcher = 0;
    vec3d dir;
    uint32_t target = 0;
    uint8_t flags = 0;
    uint8_t type = 0;
    uint8_t targetType = 0;
    uint8_t targetOwner = 0;
    vec3d targetPos;
};

struct uamessage_setState: uamessage_base
{
    uint32_t id = 0;
    uint32_t setFlags = 0;
    uint32_t unsetFlags = 0;
    uint8_t newStatus = 0;
    uint8_t classID = 0;
    uint8_t sp[2] = {0};
};


struct vhcldata
{
    int16_t pos_x = 0;
    int16_t pos_y = 0;
    int16_t pos_z = 0;
    int16_t vp = 0;
    int8_t roll = 0;
    int8_t pitch = 0;
    int8_t yaw = 0;
    uint8_t specialinfo = 0;
    uint32_t ident = 0;
    int32_t energy = 0;

    enum SI_FLAGS
    {
        SI_NORENDER = 1,
        SI_LAND = 2,
        SI_YPAGUN = 4,
        SI_UNK = 8,
        SI_ROBO = 0x10,
        SI_DSETTED = 0x20
    };
};

struct vhcldataE : vhcldata
{
    vec3d speed;
};

struct vhcldatahdr
{
    uint16_t number = 0;
    uint16_t size = 0;
    uint32_t diffTime = 0;
};

struct uamessage_vhclData : uamessage_base
{
    vhcldatahdr hdr;
};

struct uamessage_vhclDataI : uamessage_vhclData
{
    vhcldata data[1024];
};

struct uamessage_vhclDataE : uamessage_vhclData
{
    vhcldataE data[1024];
};

struct uamessage_dead : uamessage_base
{
    uint32_t id = 0;
    uint32_t newParent = 0;
    uint32_t killer = 0;
    uint8_t landed = 0;
    uint8_t classID = 0;
    uint8_t killerOwner = 0;
    uint8_t dp = 0;
};


struct uamessage_vhclEnergy : uamessage_base
{
    uint32_t id = 0;
    int32_t energy = 0;
    uint32_t killer = 0;
    uint8_t killerOwner = 0;
    uint8_t ep[3] = {0};
};

struct uamessage_sectorEnergy : uamessage_base
{
    vec3d pos;
    int32_t energy = 0;
    uint32_t whoHit = 0;
    uint8_t sectOwner = 0;
    uint8_t ep[3] = {0};
};

struct uamessage_startBuild : uamessage_base
{
    uint32_t bproto = 0;
    int16_t sec_x = 0;
    int16_t sec_y = 0;
};

struct uamessage_bldVhcl : uamessage_base
{
    struct bldVhcl
    {
        uint32_t id = 0;
        vec3d base;
        vec3d pos;
        int16_t protoID = 0;
        uint8_t bldp[2] = {0};
    };

    bldVhcl vhcl[8];
};

struct uamessage_viewer : uamessage_base
{
    uint32_t id = 0;
    uint32_t launcher = 0;
    uint8_t classID = 0;
    uint8_t view = 0;
    uint8_t vp[2] = {0};
};

struct uamessage_syncgame : uamessage_base
{
    enum { MAX_GUNS = 32 };
    uint32_t hostID = 0;
    uint32_t gunCount = 0;          // protocol 2: how many of gun[] are filled (the 1998 message had 8, no count)
    uint32_t gun[ MAX_GUNS ] = {0};
};

struct uamessage_hostDie : uamessage_base
{
    uint32_t killer = 0;
    uint8_t killerOwner = 0;
    uint8_t hdp[3] = {0};
};

struct uamessage_message : uamessage_base
{
    char message[64] = {0};
};

struct uamessage_kick : uamessage_base
{
    char text[64] = {0};
};

struct uamessage_upgrade : uamessage_base
{
    int16_t upgradeID = 0;
    int16_t enable = 0;
};

struct uamessage_fraction : uamessage_base
{
    int16_t freefrac = 0;
    int16_t newfrac = 0;
};

struct uamessage_welcome : uamessage_base
{
    int16_t fraction = 0;
    uint8_t rdy = 0;
    //uint8_t cd;
};

struct uamessage_ready : uamessage_base
{
    uint8_t rdy = 0;
    uint8_t rp[3] = {0};
};

typedef uamessage_base uamessage_requpdate;

struct vhclUpdData
{
    uint8_t type = 0;
    uint8_t status = 0;
    uint8_t vhclID = 0;
    int8_t rot_x = 0;
    int8_t rot_y = 0;
    int8_t rot_z = 0;
    uint8_t pp[2] = {0};
    uint32_t status_flg = 0;
    uint32_t gid = 0;
    int32_t engy = 0;
    vec3d pos;
};

struct uamessage_update : uamessage_base
{
    uint32_t sz = 0;
    uint32_t num = 0;
    vhclUpdData data[1024];
};

struct uamessage_impulse : uamessage_base
{
    uint32_t id = 0;
    vec3d pos;
    int32_t impulse = 0;
    float mass = 0.0;
    vec3d dir;
    float dir_len = 0.0;
};

struct uamessage_logmsg : uamessage_base
{
    uint32_t sender = 0;
    uint8_t senderOwner = 0;
    uint8_t lgp[3] = {0};
    int32_t pri = 0;
    int32_t id = 0;
    int32_t pr1 = 0;
    int32_t pr2 = 0;
    int32_t pr3 = 0;
};

struct uamessage_reorder : uamessage_base
{
    uint32_t mode = 0;
    uint32_t comm = 0;
    uint32_t commID = 0;
    uint32_t num = 0;
    uint32_t sz = 0;
    uint32_t units[500] = {0};
};

struct uamessage_startPlasma : uamessage_base
{
    uint32_t time = 0;
    float scale = 0.0;
    uint32_t id = 0;
    vec3d pos;
    mat3x3 dir;
};

struct uamessage_endPlasma : uamessage_base
{
    uint32_t id = 0;
};

struct uamessage_startBeam : uamessage_base
{
    vec3d pos;
    uint32_t id = 0;
};

struct uamessage_endBeam : uamessage_base
{
    uint32_t id = 0;
};

struct uamessage_exit : uamessage_base
{
    uint8_t norm = 0;
    uint8_t qp[3] = {0};
};

struct uamessage_setLevel : uamessage_base
{
    char hostName[64] = {0};
    uint32_t lvlID = 0;
    uint8_t fractions[4] = {0};
};

typedef uamessage_setLevel uamessage_lobbyInit;

struct uamessage_crc : uamessage_base
{
    uint32_t checksum = 0;
    uint32_t lvlID = 0;     // protocol 2: the level the checksum is for (a late one for another level is ignored)
};

struct uamessage_ping: uamessage_base
{
    uint32_t timestamp = 0;
};

struct uamessage_startproblem: uamessage_base
{
    uint32_t problem = 0;
};

struct uamessage_endproblem: uamessage_base
{
    uint32_t solved = 0;
};

struct uamessage_cd : uamessage_base
{
    uint8_t cd = 0;
    int8_t rdy = 0;
    uint8_t cd_p[2] = {0};
};

struct uamessage_refuse : uamessage_base
{
    uint8_t reason = 0;             // NetJoin::Refusal
    uint8_t rp[3] = {0};
    uint32_t hostChecksum = 0;      // REFUSE_DATA: the host's data checksum and the one received from the player
    uint32_t yourChecksum = 0;
};

// State summary (src/net_digest.h): units and station energy per owner as the sender sees them, sectors per owner
struct uamessage_digest : uamessage_base
{
    uint32_t seq = 0;
    uint32_t gameTime = 0;
    uint16_t units[8] = {0};
    uint16_t sectors[8] = {0};
    int32_t energy[8] = {0};
    uint32_t dropped = 0;           // messages the sender dropped as malformed so far
};

struct uamessage_score : uamessage_base
{
    std::array<World::TPlayerStatus, World::CVFractionsCount> status;
};

// Shared station (src/net_shared.h), sent by the host only
struct uamessage_shared : uamessage_base
{
    enum Kind : uint8_t
    {
        KIND_STATION = 1,   // every second: the shared station's energy pools (value: energy, max, vehicle pool, beam pool)
        KIND_END = 2,       // the mission ended on the host (result below); the guest's mission ends too
        KIND_BUILT = 3,     // a building stands (value: sector x, sector y, building id, owner)
        KIND_UPGRADE = 4,   // a tech upgrade was taken on the host (value: sector x, sector y, upgrade index, owner)
        KIND_BRIEF = 5,     // lobby, co-op campaign (src/coop_page.h): the host opened (value 1) or closed (0) the briefing
        KIND_START = 6      // a building was started (value: sector x, sector y, building id, owner)
                            // KIND_START and KIND_BUILT carry the sector's build number (result: low byte, shp: high
                            // byte; src/shared_play.h BuildSeqs): a guest applies only a newer one
    };
    enum Result : uint8_t
    {
        END_WON = 1,
        END_LOST = 2,
        END_QUIT = 3,       // the host left (quit the game, the window closed): the session is over
        END_ENDED = 4,      // the host ended the mission from its menu (Exit Mission): the session goes on
        END_RESTART = 5,    // the host restarts this mission (value[0]: the level; src/coop_flow.h): the session goes on
        END_RETURN = 6      // the host returned everyone to the lobby: the session goes on
    };
    uint8_t kind = 0;
    uint8_t result = 0;
    uint8_t fillMode = 0;           // KIND_STATION: the station's fill mode
    uint8_t shp = 0;
    uint32_t level = 0;             // the campaign mission
    int32_t value[4] = {0};
};



// Test aid (UA_MP_QUIT_AFTER): the mission was left on purpose and the game should now quit from the menu
bool yw_NetTestQuitWanted();

// Host, before the start: every other player in the session has sent a data checksum for the current level that
// matches this game's (and is not about to be removed). False names the first player still waited for.
bool yw_NetAllDataConfirmed(NC_STACK_ypaworld *yw, std::string *waitingFor);

// Shared station: sector state as the host has it, up to kCells sectors per message
struct uamessage_sharedCells : uamessage_base
{
    enum { kCells = 32 };
    struct Cell
    {
        uint16_t index = 0;         // y * map width + x
        uint8_t owner = 0;
        uint8_t health[9] = {0};    // buildings_health, row by row (3 x 3)
    };
    uint32_t level = 0;
    uint8_t count = 0;
    uint8_t scp[3] = {0};
    Cell cells[kCells];
};

// Shared station: after a station's full update, its units' command ids at full width (several messages if needed)
struct uamessage_sharedCmds : uamessage_base
{
    enum { kPairs = 48 };
    struct Pair
    {
        uint32_t id = 0;
        uint32_t cmd = 0;
    };
    uint32_t level = 0;
    uint32_t station = 0;
    uint8_t count = 0;
    uint8_t scp[3] = {0};
    Pair pairs[kPairs];
};

// Shared station, playing together (src/shared_play.h): a fixed body after the header, coded there
template <uint32_t N>
struct uamessage_sharedBody : uamessage_base
{
    uint8_t body[N] = {0};
};
typedef uamessage_sharedBody<SharedPlay::kOrderBody> uamessage_gorder;
typedef uamessage_sharedBody<SharedPlay::kResultBody> uamessage_gresult;
typedef uamessage_sharedBody<SharedPlay::kLeaseBody> uamessage_lease;
typedef uamessage_sharedBody<SharedPlay::kStateBody> uamessage_leaseState;

// Shared station (src/net_shared.h). The session's state on this machine (reset when a session ends).
extern NetShared::Session g_netShared;
// Host: tell every guest how the mission ended (called once, before this machine leaves the session)
void yw_NetSharedMissionEnd(NC_STACK_ypaworld *yw);
// Host: a tech upgrade was taken for the shared station (the guests take it too)
void yw_NetSharedUpgrade(NC_STACK_ypaworld *yw, int x, int y, int upgrade);
// Host, before the start: every live connection's mission data was checked (by connection, for this level)
bool yw_NetSharedDataConfirmed(NC_STACK_ypaworld *yw, std::string *waitingFor, const std::set<uint64_t> *only = nullptr);
// Host: a building stands (sent to the guests, which finish it only then)
void yw_NetSharedBuilt(NC_STACK_ypaworld *yw, const Common::Point &cellId, int owner, uint8_t buildID);
// Host: a building was started (the guests start it too, numbered with its sector's finish)
void yw_NetSharedBuildStart(NC_STACK_ypaworld *yw, const Common::Point &cellId, int owner, uint8_t buildID);
// Guest: an order the player gave is swallowed (orders come later); true = swallowed, the orders are not executed
bool yw_NetSharedSwallowOrders(NC_STACK_ypaworld *yw);
// ... and an interface action left after the order capture is dropped there (it executes nothing)
void yw_NetSharedDropLeftover(NC_STACK_ypaworld *yw);
// The host's end wait: reads the network once through the normal checks (control messages dispatched, leaves handled)
bool yw_NetEndWaitPump(NC_STACK_ypaworld *yw);
// The host: the mission's END (as it was sent, its number included) again to one binding
void yw_NetSharedResendEnd(NC_STACK_ypaworld *yw, const NetSeats::Binding &b);
// the shared-session message layouts (src/shared_play.cpp reads the end confirmation with them)
const std::vector<NetMsgCheck::Layout> &yw_netSharedLayouts();
// a position that is finite and on the map with a sector of margin
bool yw_netPosOnMapPublic(NC_STACK_ypaworld *yw, const vec3d &v);
// a co-op guest whose mission ended with the host gone: how (NC_STACK_windp::EndKind: the host left, the connection was
// lost, the host let it go, removed it, left it behind or refused it), for the lines shown afterwards
int yw_netSharedGoneKind();
// Guest: the camera on this machine's viewer (nothing simulated here sets it), every frame after the unit updates
void yw_NetSharedGuestView(NC_STACK_ypaworld *yw, bool held);
#ifdef UA_TEST_HOOKS
// Test builds (UA_MP_THEN_VERSUS): the next network mission is timed and left on its own again
void yw_NetTestNewMission();
// Test builds: count messages sent outside a shared session whose reserved header bytes (8..11, 13..15) are not 0
void yw_NetTestCountHeader(const uamessage_base *m);
#endif
// Shared station: the outgoing path every game message takes (src/yw.cpp): the seat and phase bytes; a guest's
// world messages are held back (false: not sent)
bool yw_NetSharedOutgoing(NC_STACK_ypaworld *yw, uamessage_base *data);
// Shared station: what this machine knows about the sender of a message that came on connection `conn` (its seat
// from the connection, its phase, this session's level and mission; the header's seat and phase bytes as stated).
// `control`: for a control message (a seat still being checked may send those).
NetMsgCheck::SharedContext yw_NetSharedContext(NC_STACK_ypaworld *yw, uint64_t conn, const uint8_t *msg, bool control);
// the policy phase (NetMsgCheck::PB_*) of a seat state (src/net_seats.h): joining, lobby, loading, mission, ending; 0 = none
uint8_t yw_NetSharedPolicyOf(uint8_t seatState);
// A new session (host or guest): shared station for `level`, or none (level 0)
void yw_NetSharedSetSession(NC_STACK_ypaworld *yw, bool host, int level);
// A shared guest takes the host's selection (CK_SELECTION, already judged newer): false when not in its lobby now
bool yw_NetSharedTakeSelection(NC_STACK_ypaworld *yw, int level);
// Lobby: the session's mission changed to `level` (the host chose another one; a guest was told by UAMSG_SETLEVEL)
void yw_NetSharedNewLevel(NC_STACK_ypaworld *yw, int level);
// A shared guest now plays the host's campaign (src/coop_manifest_net.h): the lobby's mission looked up again in it and
// its data check sent for it
void yw_NetSharedRecheck(NC_STACK_ypaworld *yw);

#endif
