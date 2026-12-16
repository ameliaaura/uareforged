#ifndef UA_COOP_REPORT_NET_H
#define UA_COOP_REPORT_NET_H

// The kill tally's and shared debriefing's ONE adapter to the network (defined in src/kill_credit_engine.cpp).
// Nothing here sends or receives: the network code carries the bytes and calls these entry points. Every entry
// point marked "TO BE WIRED BY THE SESSION FOUNDATION" has a default that is right for today's two-player session (one
// guest, one lease) and is replaced when the four-seat registry calls it.
//
// Slots: 0 the host's player, 1..3 the guests (the session's numbered seats 1..4 minus 1). Participant: a number
// the roster gives each person for the session (never 0); a seat taken by someone new gets a new participant, so
// counts never merge by seat.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class NC_STACK_ypaworld;
class NC_STACK_ypabact;

namespace CoopReportNet
{
// TO BE WIRED BY THE SESSION FOUNDATION: on the host, the slot (1..3) of the guest whose lease drives `u` (-1: none),
// and the participant in a slot now (0: empty). Defaults until then: the participant the default roster (below)
// found in that seat; today's one lease belongs to the first guest in the session. nullptr puts a default back.
typedef int (*LeaseSlotFn)(const NC_STACK_ypabact *u);
typedef uint32_t (*ParticipantFn)(int slot);
void SetResolvers(LeaseSlotFn leaseSlot, ParticipantFn participant);

// TO BE WIRED BY THE SESSION FOUNDATION: on the host, the roster: call it for every participant when it joins, when
// its seat or name changes and when it leaves (present = false). The participant number is the key of everything
// (rows, totals, names); the seat is only shown, so a player who comes back in another seat with the same number has
// one row. A mission's rows are the participants present when it starts plus everyone who joins during it; one who
// leaves keeps the row for that mission's debriefing only. Names: UTF-8, cut to 31 bytes, unprintable characters
// dropped; they have no authority. The first call switches off the default roster (the shared session's seats polled
// on the host, a new participant whenever a seat is taken, the same one again when a callsign that left the mission
// comes back).
void NoteParticipant(int slot, uint32_t participant, const std::string &name, bool present);

// TO BE WIRED BY THE SESSION FOUNDATION: the host's number for the running mission (the shared envelope's mission
// field); kept in the report so a guest takes only the report of its own mission. 0 until set.
void SetMission(uint32_t mission);

// TO BE WIRED BY THE SESSION FOUNDATION: the host, when it decides the mission's end: the history, the tally and the
// END time are frozen at the first call and the encoded report returned: the full report (at most CoopReport::kMaxBytes)
// or, summaryOnly, the END summary alone (rows by participant with names, kills and losses, team counts, final stats,
// the end time; a few hundred bytes up to 25 rows) for the END message, the full report following on the stream. The
// host's own debriefing shows the same frozen report. false: no shared session is hosted here (nothing to send).
bool EncodeOnHost(NC_STACK_ypaworld *yw, std::vector<uint8_t> *out, bool summaryOnly = false);

// TO BE WIRED BY THE SESSION FOUNDATION: a guest, when report bytes (summary or full) arrived: decoded and checked
// (layout, counts, history records and frame times against the host's end time, the mission's level and number, the
// announced key from ExpectOnGuest); a good one is staged for the debriefing. The first good report of a key is kept:
// once a full report is shown nothing replaces it or restarts its replay, a repeat is ignored without effect; a full
// report may follow a summary of the same key only with the same totals. Staged while the debriefing is open (late),
// it is shown at once. Returns CoopReport::E_OK (staged or a repeat ignored) or the refusal; a refused report changes
// nothing.
int DecodeOnGuest(const uint8_t *p, size_t n, uint32_t level, uint32_t mission);
// TO BE WIRED BY THE SESSION FOUNDATION: the same for the END summary carried by the END message (E_FLAGS for a full
// report): a guest whose replay history never comes still shows the host's totals, names and playing time.
int StageSummaryOnGuest(const uint8_t *p, size_t n, uint32_t level, uint32_t mission);

// TO BE WIRED BY THE SESSION FOUNDATION: a guest whose host announced a report: only that key is taken; its
// debriefing says "Receiving the replay" for up to 3 seconds of real time, then "Replay unavailable" (a report
// arriving later for the still open debriefing is still shown).
void ExpectOnGuest(uint32_t level, uint32_t mission);

// The debriefing calls this itself when it starts and each frame a report is staged (src/yw_brif.cpp); only an open
// debriefing takes a report. A guest's report is checked again against this machine's level (map size, vehicle,
// weapon and building numbers); a history that fails is not replayed (the totals still show). true = a report is shown.
bool ApplyToDebrief(NC_STACK_ypaworld *yw);

// Between missions only: release every report, the presentation key, the replay buffers and the mission's tally.
// Called by the next mission's load and when the debriefing is freed.
void Clear();
// TO BE WIRED BY THE SESSION FOUNDATION: the session closed: Clear() and the roster (participants, names) released.
void SessionEnd();
}

#endif
