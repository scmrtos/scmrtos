//******************************************************************************
//*
//*     FULLNAME:  Single-Chip Microcontroller Real-Time Operating System
//*
//*     NICKNAME:  scmRTOS
//*
//*     PURPOSE:  Condition variable extension.
//*
//*     Version: v5.2.0
//*
//*
//*     Copyright (c) 2003-2021, scmRTOS Team
//*
//*     Permission is hereby granted, free of charge, to any person
//*     obtaining  a copy of this software and associated documentation
//*     files (the "Software"), to deal in the Software without restriction,
//*     including without limitation the rights to use, copy, modify, merge,
//*     publish, distribute, sublicense, and/or sell copies of the Software,
//*     and to permit persons to whom the Software is furnished to do so,
//*     subject to the following conditions:
//*
//*     The above copyright notice and this permission notice shall be included
//*     in all copies or substantial portions of the Software.
//*
//*     THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
//*     EXPRESS  OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
//*     MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
//*     IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
//*     CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
//*     TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH
//*     THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
//*
//*     =================================================================
//*     Project sources: https://github.com/scmrtos/scmrtos
//*     Documentation:   https://github.com/scmrtos/scmrtos/wiki/Documentation
//*     Wiki:            https://github.com/scmrtos/scmrtos/wiki
//*     Sample projects: https://github.com/scmrtos/scmrtos-sample-projects
//*     =================================================================
//*
//******************************************************************************
//*     Condition variable extension by Anton B. Gusev, Copyright (c) 2026

#pragma once

#include <scmRTOS.h>
#include <limits>
#include <type_traits>

namespace OS
{

//------------------------------------------------------------------------------
//
// Condition variable. See README.md / README_ru.md in ext/condition-variable.
//
class TConditionVariable : protected TService
{
public:
    TConditionVariable() : ProcessMap(0) { }

    // Waiters are registered in THIS object's ProcessMap, so the object
    // has identity: a copy would split the waiters map in two and any
    // notification would wake processes of one half only.
    TConditionVariable(const TConditionVariable&) = delete;
    TConditionVariable& operator=(const TConditionVariable&) = delete;
    TConditionVariable(TConditionVariable&&) = delete;
    TConditionVariable& operator=(TConditionVariable&&) = delete;

    // timeout == 0 - wait forever; returns false on timeout.
    bool wait(TMutex& mx, timeout_t timeout = 0);

    // Predicate form; the timeout overload is selected for arithmetic arguments.
    template <class Predicate>
    typename std::enable_if<!std::is_convertible<Predicate, timeout_t>::value>::type
    wait(TMutex& mx, Predicate pred)
    {
        while(!pred())
            wait(mx);
    }

#if scmRTOS_SYSTEM_TICKS_ENABLE == 1
    // Absolute deadline in kernel ticks: spurious wakeups do not extend
    // the wait. Returns true if pred() became true, false on timeout.
    template <class Predicate>
    bool wait_for(TMutex& mx, Predicate pred, timeout_t timeout)
    {
        const tick_count_t Deadline = OS::get_tick_count() + timeout;

        while(!pred())
        {
            const tick_count_t Remaining = Deadline - OS::get_tick_count();
            // Remaining == 0 - deadline reached;
            // Remaining > timeout - the counter passed the deadline while we were out.
            if(!Remaining || Remaining > static_cast<tick_count_t>(timeout))
                return false;

            wait(mx, Remaining > static_cast<tick_count_t>(std::numeric_limits<timeout_t>::max())
                       ? std::numeric_limits<timeout_t>::max()
                       : static_cast<timeout_t>(Remaining));
        }
        return true;
    }
#endif // scmRTOS_SYSTEM_TICKS_ENABLE

    // notify_one() wakes the highest priority waiter; notify_all() - all waiters.
    void notify_one();
    void notify_one_isr();
    void notify_all();
    void notify_all_isr();

protected:
    volatile TProcessMap ProcessMap;
};

inline bool TConditionVariable::wait(TMutex& mx, timeout_t timeout)
{
    // "release mutex + suspend" must be atomic, in two steps:
    //
    //  * unlock_isr() instead of unlock(): TMutex::unlock() wakes the next
    //    mutex waiter AND calls the scheduler, which switches context even
    //    under the critical section below (its context-switch loop opens
    //    interrupts deliberately). A preempting higher-priority waiter
    //    could notify before the current process is in the waiters map,
    //    and the notification would be lost. unlock_isr() only marks the
    //    next waiter ready; the switch happens in suspend() below, when
    //    the state is already consistent.
    //  * the outer critical section closes the remaining gap against ISRs
    //    (notify_*_isr() from an interrupt must not observe the window
    //    between unlock and suspend either).
    TCritSect cs;

    mx.unlock_isr();

    cur_proc_timeout() = timeout;
    suspend(ProcessMap);

    const bool timed_out = is_waked_up(ProcessMap);
    cur_proc_timeout() = 0;

    mx.lock();
    return !timed_out;
}

inline void TConditionVariable::notify_one()
{
    TCritSect cs;
    resume_next_ready(ProcessMap);
}

inline void TConditionVariable::notify_one_isr()
{
    TCritSect cs;
    resume_next_ready_isr(ProcessMap);
}

inline void TConditionVariable::notify_all()
{
    TCritSect cs;
    resume_all(ProcessMap);
}

inline void TConditionVariable::notify_all_isr()
{
    TCritSect cs;
    resume_all_isr(ProcessMap);
}

} // ns OS
