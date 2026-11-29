#ifndef REPORT_CHECK_H_INCLUDED
#define REPORT_CHECK_H_INCLUDED

// One round of "Your reports" status lookups (src/report_box.cpp), with no engine in it (tests/report_list_test.cpp).
//
// The worker asks the references one after another through `ask` (the platform GET in the game, a fake in the tests).
// Everything it hands over (the references it started, the answers, and `done`) is written under one lock, and Poll
// takes all of it under that same lock: when Poll says done, every answer is in what it returned, so an answer published
// at the last moment is never lost. Stop cancels, waits for the worker (bounded) and hands back its last answers; a job
// whose worker has not finished stays Alive, and the caller must not start another one until it has finished.

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "report_list.h"

namespace ReportCheck
{
// ask(ref, reply, retryAfterHeader, cancel) -> HTTP status or < 0 (-1 no connection, -2 timed out, -3 cancelled)
typedef std::function<int(const std::string &, std::string *, long *, const std::atomic<bool> *)> AskFn;

struct Taken
{
    std::vector<std::string> started;                                 // requests that went out (answered or not)
    std::vector<std::pair<std::string, ReportList::Answer>> answers;  // in order
    bool done = false;                                                // the worker has finished: nothing more will come
};

class Job
{
public:
    // Starts the worker at once. It keeps the job alive until it has finished.
    static std::shared_ptr<Job> Start(const std::vector<std::string> &refs, AskFn ask)
    {
        std::shared_ptr<Job> job(new Job());
        job->m_refs = refs;
        std::thread([job, ask]() { job->Run(ask); }).detach();
        return job;
    }

    // Everything handed over since the last call, and whether the worker has finished (read under the same lock).
    Taken Poll()
    {
        Taken t;
        std::lock_guard<std::mutex> g(m_m);
        t.started.swap(m_started);
        t.answers.swap(m_answers);
        t.done = m_done;
        return t;
    }

    // Cancel, wait up to waitMs for the worker to finish, then hand back what it left. t.done = false: still running
    // (its curl child is being stopped); call Stop or Poll again later before starting another job.
    Taken Stop(int waitMs)
    {
        m_cancel = true;
        {
            std::unique_lock<std::mutex> lk(m_m);
            m_cv.wait_for(lk, std::chrono::milliseconds(waitMs), [this]() { return m_done; });
        }
        return Poll();
    }

    bool Alive()
    {
        std::lock_guard<std::mutex> g(m_m);
        return !m_done;
    }

private:
    Job() {}

    void Run(AskFn ask)
    {
        for (const std::string &ref : m_refs)
        {
            if ( m_cancel )
                break;
            {
                std::lock_guard<std::mutex> g(m_m);
                m_started.push_back(ref); // counted as asked from here on, answered or not
            }
            std::string reply;
            long ra = -1;
            const int st = ask(ref, &reply, &ra, &m_cancel);
            const ReportList::Answer a = ReportList::ParseStatus(st, reply, ref, ra);
            {
                std::lock_guard<std::mutex> g(m_m);
                m_answers.push_back({ref, a}); // an answer that came in is kept even when cancelled meanwhile
            }
            if ( a.check != ReportList::CK_OK && a.check != ReportList::CK_BAD_REF )
                break; // a wait, no answer, or cancelled: nothing more this round
        }
        {
            std::lock_guard<std::mutex> g(m_m);
            m_done = true;
        }
        m_cv.notify_all();
    }

    std::vector<std::string> m_refs;
    std::mutex m_m;
    std::condition_variable m_cv;
    std::vector<std::string> m_started;
    std::vector<std::pair<std::string, ReportList::Answer>> m_answers;
    bool m_done = false;
    std::atomic<bool> m_cancel{false};
};
}

#endif // REPORT_CHECK_H_INCLUDED
