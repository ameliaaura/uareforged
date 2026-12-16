#ifndef UA_MEET_CLIENT_H
#define UA_MEET_CLIENT_H

#include "meet_protocol.h"

namespace Meet
{
// One worker owns the outstanding request and the host secret. Starting
// another operation supersedes the previous one, including unread results.
enum State { Idle, Asking, Open, Joined, Knocking, Refused, Away, NoAnswer, Disabled, Expired, Version, Full, Busy, Unavailable };
struct Result
{
    State state = Idle;
    std::string code, version, room;
    std::vector<int> knocks;
    bool answerFailed = false;
    uint64_t key = 0;
    bool posted = false;
    Address host;
    std::vector<Address> guests;
};

bool Enabled();
void Host(const std::string &game, uint64_t key, const Address &address, const std::string &roomSecret = {});
bool Respond(int knock, bool allow);
void Join(const std::string &game, const std::string &code, const Address &address);
Result Poll(); // consumes guest addresses once
void Stop();
bool CloseUnconfirmed();
}
#endif
