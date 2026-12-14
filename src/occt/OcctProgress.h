// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// OCCT's builders stop when the work's time limit is up (core/Interrupt.h); with no limit open, never. Card 61A for
// fillets and chamfers, card 77L for Booleans: a fuse of a grooved body ran on for minutes after a form step's time.

#include <Message_ProgressIndicator.hxx>
#include <Message_ProgressRange.hxx>

#include <atomic>
#include <thread>

#include "core/Interrupt.h"

namespace dn::occt {

class StopWhenInterrupted : public Message_ProgressIndicator {
public:
    // A limit belongs to the thread that opened it: OCCT's own worker threads (SetRunParallel) see what this one saw.
    Standard_Boolean UserBreak() override
    {
        if (std::this_thread::get_id() == m_owner && dn::interrupted()) m_stopped = true;
        return m_stopped ? Standard_True : Standard_False;
    }

protected:
    void Show(const Message_ProgressScope&, const Standard_Boolean) override {}
    void Reset() override { m_stopped = false; }

private:
    const std::thread::id m_owner = std::this_thread::get_id();
    std::atomic<bool> m_stopped{false};
};

inline Message_ProgressRange stopRange()
{
    static thread_local Handle(StopWhenInterrupted) indicator = new StopWhenInterrupted();
    return indicator->Start();
}

}  // namespace dn::occt
