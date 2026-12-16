#include "meet_client.h"
#include "usage_stats.h"
#include "net_join.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <future>
#include <random>
#include <thread>

namespace Meet
{
namespace
{
using Clock = std::chrono::steady_clock;
using Seconds = std::chrono::seconds;

std::string Base()
{
#ifdef UA_TEST_HOOKS
    const char *s = getenv("UA_TEST_MEET_PORT");
    const std::string p = s ? s : "";
    if ( p.empty() || p.size() > 5 || p.find_first_not_of("0123456789") != std::string::npos ||
         std::atoi(p.c_str()) < 1 || std::atoi(p.c_str()) > 65535 ) return {};
    return "http://127.0.0.1:" + p + "/api/meet/v1/";
#elif defined(UA_MEET_LIVE) && !defined(__ANDROID__)
    return "https://uareforged.pages.dev/api/meet/v1/";
#else
    return {};
#endif
}

struct Job
{
    bool host = false;
    std::string game, code, key;
    Address addr;
    std::string roomSecret;
};

struct Answer
{
    int http = 0;
    Value data;
    std::string status;
    long pause = 0;
    State Failure() const
    {
        if ( http == 404 || http == 405 ) return Disabled;
        if ( http == 410 || status == "bad_code" ) return Expired;
        if ( http == 409 && status == "other_version" ) return Version;
        if ( http == 409 && status == "full" ) return Full;
        return http == 429 || http == 503 ? Busy : Unavailable;
    }
};

class Worker
{
    std::mutex lock;
    std::condition_variable changed;
    bool done = false, pending = false;
    unsigned generation = 0;
    std::atomic<bool> cancel{false};
    Job next;
    Result result;
    Clock::time_point uncertainUntil;
    // Shared by the wait and answer requests. A new lobby or a second button
    // press cannot evade a Retry-After from the previous attempt.
    std::map<std::string, Clock::time_point> allowed;
    std::minstd_rand jitter{(unsigned)Clock::now().time_since_epoch().count()};
    int decision = 0;
    std::mutex rateLock;
    std::thread thread;

    Answer Post(const std::string &action, const std::string &fields, int family, bool closing = false)
    {
        Answer a;
        const auto now = Clock::now();
        std::unique_lock<std::mutex> rate(rateLock);
        if ( now < allowed[action] )
        {
            a.http = 429;
            a.pause = std::chrono::duration_cast<Seconds>(allowed[action] - now).count() + 1;
            return a;
        }
        rate.unlock();
        const std::string base = Base(), body = "{\"v\":1" + fields + "}";
        if ( base.empty() || body.size() > 2048 || (cancel && !closing) ) return a;
        std::string text;
        long retry = -1;
        const int timeout = (action == "wait" || action == "knock_wait") ? 40000 : 10000;
        a.http = UsageStats::MeetPost(base + action, body, timeout, &text, closing ? nullptr : &cancel, &retry, family);
        if ( a.http >= 200 && !(a.http >= 300 && a.http < 400) && Reader(text).Parse(a.data) )
            a.status = a.data["status"].String();
        else
            a.data = Value();
        a.pause = std::max(retry, (long)a.data["retry_after"].Number());
        rate.lock();
        if ( a.pause > 0 ) allowed[action] = Clock::now() + Seconds(a.pause);
        if ( action == "open" && a.http < 0 )
            allowed[action] = std::max(allowed[action], Clock::now() + Seconds(60));
        return a;
    }

    bool Publish(unsigned id, Result r)
    {
        std::lock_guard<std::mutex> guard(lock);
        if ( generation != id || done ) return false;
        for ( const Address &guest : result.guests )
            if ( r.guests.size() < 3 ) r.guests.push_back(guest);
        if ( r.state == Open )
        {
            for ( int k : result.knocks )
                if ( r.knocks.size() < 3 ) r.knocks.push_back(k);
            r.answerFailed = r.answerFailed || result.answerFailed;
        }
        result = std::move(r);
        return true;
    }

    void AddFamily(Address addr, const Value &recorded, const std::string &auth)
    {
        addr.home = 0; // only open accepts home fields
        if ( addr.six.Is6() && !recorded["v6"].Yes() ) Post("also", auth + addr.Fields(), 6);
        else if ( addr.ip && !recorded["v4"].Yes() ) Post("also", auth + addr.Fields(), 4);
    }

    void Run(const Job &j, unsigned id)
    {
        Result r;
        r.state = Unavailable;
        // Only numbers, the invite alphabet and the transport's own
        // constrained identity are used in outgoing JSON strings.
        if ( (!j.host && j.code.empty()) || j.game.empty() || j.game.size() > 120 || j.game.find_first_not_of(
             "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789| ._+-,") != std::string::npos )
        {
            Publish(id, r);
            return;
        }
        const bool knocking = !j.host && !Room(j.code).empty();
        std::string fields = ",\"game\":\"" + j.game + (j.host ? "\",\"key\":\"" + j.key :
                             knocking ? "\",\"room\":\"" + j.code.substr(2) : "\",\"code\":\"" + j.code)
                           + "\"" + j.addr.Fields();
        if ( j.host && j.roomSecret.size() == 32 && j.roomSecret.find_first_not_of("0123456789abcdef") == std::string::npos )
            fields += ",\"room_secret\":\"" + j.roomSecret + "\",\"room_mode\":\"ask\"";
        int family = j.addr.ip || !j.addr.six.Is6() ? 4 : 6;
        const std::string action = j.host ? "open" : knocking ? "knock" : "join";
        Answer a = Post(action, fields, family);
        const int need = a.data["need"].Number();
        if ( a.status == "wrong_family" && !a.pause && (need == 4 || need == 6) )
        {
            family = need;
            a = Post(action, fields, family);
        }
        if ( !j.host )
        {
            if ( knocking && a.http == 202 && a.status == "knocking" && Secret(a.data["ticket"].String()) )
            {
                r.state = Knocking;
                if ( !Publish(id, r) ) return;
                r.state = Unavailable;
                const std::string auth = ",\"room\":\"" + j.code.substr(2) + "\",\"ticket\":\"" + a.data["ticket"].String() + "\"";
                AddFamily(j.addr, a.data["recorded"], auth);
                const auto deadline = Clock::now() + Seconds(65);
                for ( int holds = 0; !cancel && holds < 5 && Clock::now() < deadline; ++holds )
                {
                    a = Post("knock_wait", auth, family);
                    if ( a.http != 200 || a.status != "knocking" || a.pause ) break;
                }
            }
            if ( a.http == 200 && a.status == "ok" && a.data["game"].String() == j.game &&
                 Key(a.data["key"].String(), r.key) && a.data["posted"].kind == Value::BOOL )
            {
                r.host = Candidates(a.data["host"], Loopback());
                if ( !a.data["same_home"].Yes() ) r.host.home = 0;
                r.posted = a.data["posted"].Yes();
                if ( r.host.Any() ) r.state = Joined;
            }
            else
            {
                r.state = a.Failure();
                NetJoin::Ident host;
                if ( knocking && a.status == "refused" ) r.state = Refused;
                if ( knocking && a.status == "no_answer" ) r.state = NoAnswer;
                if ( knocking && a.status == "not_hosting" ) r.state = Away;
                if ( r.state == Version && NetJoin::ParseIdent(a.data["host_game"].String(), &host) )
                    r.version = host.version;
            }
            const std::string ticket = a.data["ticket"].String();
            if ( Publish(id, r) && r.state == Joined && r.posted && !knocking && Secret(ticket) )
                AddFamily(j.addr, a.data["recorded"], ",\"code\":\"" + j.code + "\",\"ticket\":\"" + ticket + "\"");
            return;
        }

        r.code = a.data["code"].String();
        const std::string secret = a.data["secret"].String();
        if ( a.http != 201 || a.status != "open" || r.code.empty() || Code(r.code) != r.code || !Secret(secret) )
        {
            r.code.clear();
            r.state = a.Failure();
            Publish(id, r);
            return;
        }
        const std::string auth = ",\"code\":\"" + r.code + "\",\"secret\":\"" + secret + "\"";
        const bool v4 = a.data["recorded"]["v4"].Yes(), v6 = a.data["recorded"]["v6"].Yes();
        if ( (j.addr.ip && v4) || (j.addr.six.Is6() && v6) )
        {
            const auto link = a.data["room_link"].String();
            const auto marker = link.find("/join#r=");
            if ( marker != std::string::npos && !j.roomSecret.empty() )
                r.room = Room(link.substr(marker + 6));
            r.state = Open;
            Publish(id, r);
            AddFamily(j.addr, a.data["recorded"], auth);
            int failures = 0;
            auto expires = Clock::now() + Seconds(180);
            while ( !cancel )
            {
                // A held wait can take 25 s. Answer on this worker while the
                // hold is in flight so an approval never loses a guest batch.
                auto hold = std::async(std::launch::async, [&] { return Post("wait", auth, family); });
                while ( !cancel && hold.wait_for(std::chrono::milliseconds(100)) != std::future_status::ready )
                {
                    int k = 0;
                    {
                        std::lock_guard<std::mutex> guard(lock);
                        if ( generation != id ) break;
                        std::swap(k, decision);
                    }
                    if ( !k ) continue;
                    const auto ack = Post("answer", auth + ",\"knock\":" + std::to_string(std::abs(k)) +
                                          ",\"allow\":" + (k > 0 ? "true" : "false"), family);
                    std::lock_guard<std::mutex> guard(lock);
                    if ( generation == id && !(ack.http == 200 && ack.status == "ok") )
                        result.answerFailed = true;
                }
                a = hold.get();
                if ( cancel ) break;
                auto delay = std::chrono::milliseconds(0);
                if ( a.http == 200 && a.status == "ok" && a.data["expires_in"].Number() > 0 && a.data["guests"].kind == Value::ARRAY &&
                     a.data["guests"].items.size() <= 3 )
                {
                    failures = 0;
                    expires = Clock::now() + Seconds(std::min(180, a.data["expires_in"].Number()));
                    r.guests.clear();
                    for ( const auto &entry : a.data["guests"].items )
                    {
                        Address guest = Candidates(entry, Loopback());
                        if ( guest.Any() ) r.guests.push_back(guest);
                    }
                    r.knocks.clear();
                    for ( const auto &entry : a.data["knocks"].items )
                    {
                        const int k = entry["knock"].Number();
                        if ( k > 0 && k <= 100000 && r.knocks.size() < 3 ) r.knocks.push_back(k);
                    }
                    if ( !Publish(id, r) ) break;
                }
                else if ( a.http < 0 || (a.http >= 500 && a.http != 503 && !a.status.empty()) )
                {
                    if ( ++failures > 5 ) break;
                    const int seconds = std::min(30, 1 << failures);
                    delay = std::chrono::milliseconds(seconds * std::uniform_int_distribution<int>(800, 1200)(jitter));
                }
                else if ( a.http != 429 || !a.pause ) break;
                delay = std::max(delay, std::chrono::duration_cast<std::chrono::milliseconds>(Seconds(a.pause)));
                if ( Clock::now() + delay >= expires ) break;
                if ( delay.count() )
                {
                    std::unique_lock<std::mutex> guard(lock);
                    changed.wait_for(guard, delay, [this] { return cancel.load(); });
                }
            }
        }
        Result ended;
        ended.state = a.Failure();
        Publish(id, ended);
        // Keep the secret on this worker. Even a late successful open gets
        // closed here, before the next lobby's request can be started.
        const Answer closed = Post("close", auth, family, true);
        if ( !(closed.http == 200 && closed.status == "closed") && closed.status != "no_meeting" )
        {
            std::lock_guard<std::mutex> guard(lock);
            uncertainUntil = Clock::now() + Seconds(180);
            std::lock_guard<std::mutex> rate(rateLock);
            allowed["open"] = std::max(allowed["open"], uncertainUntil);
        }
    }

    static bool Loopback()
    {
#ifdef UA_TEST_HOOKS
        return getenv("UA_TEST_LOOPBACK_OUTSIDE") != nullptr;
#else
        return false;
#endif
    }

    void Loop()
    {
        std::unique_lock<std::mutex> guard(lock);
        while ( true )
        {
            changed.wait(guard, [this] { return done || pending; });
            if ( done ) return;
            const unsigned id = generation;
            const Job job = std::move(next);
            pending = false;
            cancel = false;
            guard.unlock();
            Run(job, id);
            guard.lock();
        }
    }
public:
    ~Worker()
    {
        {
            std::lock_guard<std::mutex> guard(lock);
            done = true;
            cancel = true;
        }
        changed.notify_one();
        if ( thread.joinable() ) thread.join();
    }
    void Set(Job j)
    {
        std::lock_guard<std::mutex> guard(lock);
        ++generation;
        cancel = true;
        pending = !j.game.empty();
        decision = 0;
        result = Result();
        next = std::move(j);
        if ( pending )
        {
            result.state = Asking;
            if ( !thread.joinable() ) thread = std::thread(&Worker::Loop, this);
        }
        changed.notify_one();
    }
    bool Reply(int k, bool allow)
    {
        std::lock_guard<std::mutex> guard(lock);
        if ( decision || result.state != Open || k < 1 || k > 100000 ) return false;
        decision = allow ? k : -k;
        return true;
    }
    Result Get()
    {
        std::lock_guard<std::mutex> guard(lock);
        Result r = result;
        result.guests.clear();
        result.knocks.clear();
        result.answerFailed = false;
        return r;
    }
    bool Unconfirmed()
    {
        std::lock_guard<std::mutex> guard(lock);
        return Clock::now() < uncertainUntil;
    }
};

Worker &Client()
{
    static Worker worker;
    return worker;
}
}
bool Enabled() { return !Base().empty(); }
void Host(const std::string &game, uint64_t key, const Address &address, const std::string &roomSecret)
{
    Client().Set({true, game, {}, InviteCode::KeyText(key), address, roomSecret});
}
bool Respond(int k, bool allow) { return Client().Reply(k, allow); }
void Join(const std::string &game, const std::string &code, const Address &address)
{
    Client().Set({false, game, Token(code), {}, address, {}});
}
Result Poll() { return Client().Get(); }
void Stop() { Client().Set({}); }
bool CloseUnconfirmed() { return Client().Unconfirmed(); }
}
