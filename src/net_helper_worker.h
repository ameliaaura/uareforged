#ifndef UA_NET_HELPER_WORKER_H
#define UA_NET_HELPER_WORKER_H

// 2026-12-06: the co-op host's router helper (src/net_helper.h), its worker: one thread that alone talks to the router
// (src/net_helper_upnp.cpp, or a stand-in). The frame thread only queues jobs and takes answers; it never waits for
// the router, except once at quit for at most a bounded time (Quit). Jobs run in order, so a removal queued after a
// question cleans up whatever that question added. While a mapping is held it is renewed halfway through its lease;
// a renewal that does not confirm it is told to the frame at once (which stops showing it and asks once more).
// The question's deadline is the worker's: the router ends its own exchange by kAskLimitMs, and the worker gives a
// question up at its own limit too (a little later), answering "no answer in time" itself; the frame applies every
// answer whenever it next reads them, it keeps no timer of its own. A question is also given up inside its waits when
// the frame moved on to a newer generation (SetGeneration) or the game quits. The worker's state lives on the heap,
// shared with the thread: a thread still in a router call at quit is left behind safely (the process ends; the lease
// ends the mapping).
// No engine types (tests/net_helper_test.cpp drives it with the stand-in router).

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#ifndef _WIN32
#include <pthread.h>
#include <signal.h>
#endif

#include "net_helper.h"

namespace NetHelp
{
class Worker
{
public:
    struct Event
    {
        bool reply = false;        // an answer for generation `gen` (else a log line)
        uint32_t gen = 0;
        Reply r;
        std::string line;
    };

    // leaseSecs / askLimitMs: kLeaseSecs and a little more than kAskLimitMs in the game (the unit test shortens them)
    Worker(std::unique_ptr<Router> router, uint32_t leaseSecs = kLeaseSecs, uint32_t askLimitMs = kAskLimitMs + 500)
        : m_s(std::make_shared<Shared>())
    {
        m_s->router = std::move(router);
        m_s->leaseSecs = leaseSecs;
        m_s->askLimitMs = askLimitMs;
        std::shared_ptr<Shared> s = m_s;
        m_thread = std::thread([s]() { Run(s); });
    }

    ~Worker()
    {
        Quit(kQuitWaitMs);
    }

    void SetGeneration(uint32_t gen) { m_s->wantGen.store(gen); }

    void Ask(uint32_t gen, uint16_t port) { Push(JOB_ASK, gen, port); }
    void Remove() { Push(JOB_REMOVE, 0, 0); }

    bool Take(Event *e)
    {
        std::lock_guard<std::mutex> g(m_s->m);
        if ( m_s->events.empty() )
            return false;
        *e = m_s->events.front();
        m_s->events.pop_front();
        return true;
    }

    // nothing queued or running, and no mapping held
    bool Idle()
    {
        std::lock_guard<std::mutex> g(m_s->m);
        return m_s->jobs.empty() && !m_s->busy && !m_s->held;
    }

    // at quit: remove a held mapping, stop; wait at most waitMs. true: the thread finished (the removal done or
    // nothing to remove); false: it was still in a router call and is left behind
    bool Quit(uint32_t waitMs)
    {
        if ( !m_thread.joinable() )
            return m_finished;
        {
            std::lock_guard<std::mutex> g(m_s->m);
            m_s->jobs.push_back(Item{JOB_REMOVE, 0, 0});
            m_s->quitting = true;
        }
        m_s->cv.notify_all();
        std::unique_lock<std::mutex> l(m_s->m);
        m_finished = m_s->doneCv.wait_for(l, std::chrono::milliseconds(waitMs), [this]() { return m_s->done; });
        l.unlock();
        if ( m_finished )
            m_thread.join();
        else
            m_thread.detach();
        return m_finished;
    }

private:
    struct Item
    {
        Job job;
        uint32_t gen;
        uint16_t port;
    };

    struct Shared
    {
        std::unique_ptr<Router> router;
        uint32_t leaseSecs = kLeaseSecs;
        uint32_t askLimitMs = kAskLimitMs + 500;
        std::mutex m;
        std::condition_variable cv, doneCv;
        std::deque<Item> jobs;
        std::deque<Event> events;
        std::atomic<uint32_t> wantGen{0};
        bool quitting = false;
        bool done = false;
        bool busy = false;
        // the mapping held (worker thread only; `holding`, `held` also read under m)
        bool holding = false;  // a confirmed mapping is renewed
        bool held = false;     // the router holds (or may hold) an entry of ours
        uint32_t heldGen = 0;
        uint16_t heldPort = 0;
        uint32_t nextMs = 0;
        uint32_t askGen = 0;   // the question running now
        uint32_t askDeadline = 0;   // ... and the worker's own limit for it
    };

    void Push(Job j, uint32_t gen, uint16_t port)
    {
        {
            std::lock_guard<std::mutex> g(m_s->m);
            m_s->jobs.push_back(Item{j, gen, port});
        }
        m_s->cv.notify_all();
    }

    static uint32_t NowMs()
    {
        return (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    static bool Cancelled(void *ctx)
    {
        Shared *s = (Shared *)ctx;
        if ( s->wantGen.load() != s->askGen || (int32_t)(s->askDeadline - NowMs()) <= 0 )
            return true;
        std::lock_guard<std::mutex> g(s->m);
        return s->quitting;
    }

    static void Post(Shared &s, const Event &e)
    {
        std::lock_guard<std::mutex> g(s.m);
        if ( s.events.size() < 64 )
            s.events.push_back(e);
    }

    static void Say(Shared &s, const std::string &line)
    {
        Event e;
        e.line = line;
        Post(s, e);
    }

    static void Snapshot(Shared &s)
    {
        const bool h = s.router->Holds();
        std::lock_guard<std::mutex> g(s.m);
        s.held = h;
    }

    static void DoRemove(Shared &s)
    {
        const bool was = s.router->Holds();
        const bool removed = s.router->Remove();
        if ( was )
            Say(s, std::string(removed ? "mapping removed" : "the mapping was not removed") + ": " + s.router->Note());
        {
            std::lock_guard<std::mutex> g(s.m);
            s.holding = false;
        }
        Snapshot(s);
    }

    static void DoAsk(Shared &s, const Item &it, bool renewal)
    {
        s.askGen = it.gen;
        s.askDeadline = NowMs() + s.askLimitMs;
        if ( !renewal && s.router->Holds() )
            DoRemove(s);   // (a new question never stacks on an old mapping)
        Reply r = renewal ? s.router->Renew(it.port, s.leaseSecs, &Cancelled, &s) : s.router->Ask(it.port, s.leaseSecs, &Cancelled, &s);
        Say(s, std::string(renewal ? "renewal: " : "question: ") + s.router->Note());
        const bool late = (int32_t)(s.askDeadline - NowMs()) <= 0;
        if ( r.answer == ANS_CANCELLED && late && s.wantGen.load() == it.gen )
            r.answer = renewal ? ANS_LOST : ANS_TIMED_OUT;   // the worker's own limit: told as such, not dropped
        const uint32_t now = NowMs();
        {
            std::lock_guard<std::mutex> g(s.m);
            s.holding = r.answer == ANS_OK;
        }
        Snapshot(s);
        if ( r.answer == ANS_OK )
        {
            s.heldGen = it.gen;
            s.heldPort = it.port;
            s.nextMs = RenewAtMs(now, r.leaseSecs ? r.leaseSecs : s.leaseSecs);
            if ( renewal )
                return;   // (the frame already shows it forwarded)
        }
        else if ( r.answer == ANS_CANCELLED )
            return;   // given up: nothing is told (the frame moved on)
        Event e;
        e.reply = true;
        e.gen = it.gen;
        e.r = r;
        if ( renewal && r.answer != ANS_OK )
            e.r.answer = ANS_LOST;
        Post(s, e);
    }

    static void Run(std::shared_ptr<Shared> sp)
    {
#ifndef _WIN32
        // a router that closes its connection while it is being written to must not end the game: on this thread a
        // write to a closed connection fails (EPIPE) instead of raising SIGPIPE (a second guard beside MSG_NOSIGNAL;
        // Linux sends it to the writing thread)
        sigset_t pipe;
        sigemptyset(&pipe);
        sigaddset(&pipe, SIGPIPE);
        pthread_sigmask(SIG_BLOCK, &pipe, nullptr);
#endif
        Shared &s = *sp;
        for ( ;; )
        {
            Item it{JOB_NONE, 0, 0};
            bool renew = false;
            {
                std::unique_lock<std::mutex> l(s.m);
                for ( ;; )
                {
                    if ( !s.jobs.empty() )
                    {
                        it = s.jobs.front();
                        s.jobs.pop_front();
                        break;
                    }
                    if ( s.quitting )
                        break;
                    if ( s.holding )
                    {
                        const uint32_t now = NowMs();
                        if ( (int32_t)(s.nextMs - now) <= 0 )
                        {
                            renew = true;
                            break;
                        }
                        s.cv.wait_for(l, std::chrono::milliseconds(s.nextMs - now));
                    }
                    else
                        s.cv.wait(l);
                }
                s.busy = it.job != JOB_NONE || renew;
                if ( !s.busy && s.quitting )
                    break;
            }
            if ( renew )
            {
                if ( s.wantGen.load() == s.heldGen )
                    DoAsk(s, Item{JOB_ASK, s.heldGen, s.heldPort}, true);
                else
                    DoRemove(s);   // the frame moved on; its removal is queued too (a second one is harmless)
            }
            else if ( it.job == JOB_ASK )
            {
                if ( s.wantGen.load() == it.gen )
                    DoAsk(s, it, false);
            }
            else if ( it.job == JOB_REMOVE )
                DoRemove(s);
            Snapshot(s);
            std::lock_guard<std::mutex> g(s.m);
            s.busy = false;
        }
        std::lock_guard<std::mutex> g(s.m);
        s.done = true;
        s.doneCv.notify_all();
    }

    std::shared_ptr<Shared> m_s;
    std::thread m_thread;
    bool m_finished = false;
};
} // namespace NetHelp

#endif
