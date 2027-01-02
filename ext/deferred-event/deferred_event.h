//******************************************************************************
//*
//*     FULLNAME:  Single-Chip Microcontroller Real-Time Operating System
//*
//*     NICKNAME:  scmRTOS
//*
//*     PURPOSE:  Deferred event extension (callbacks executed in a dedicated process)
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
//*     Deferred event extension by Sergey A. Borshch, Copyright (c) 2027

#pragma once

#include <scmRTOS.h>

//------------------------------------------------------------------------------
//
//  A deferred event calls its callback once, after the given timeout. The
//  callbacks of all the events are executed one by one in a single process,
//  which the application creates; this process calls
//  OS::generic_deferred_event::process_manager() and does nothing else.
//
//  Connecting the extension, API reference and usage examples:
//  README.md / README_ru.md; a runnable sample is in the sample projects
//  repository: sample-projects/samples/linux/gcc/4-deferred-event.
//
//------------------------------------------------------------------------------

#if scmRTOS_SYSTEM_TICKS_ENABLE != 1
#error "scmRTOS deferred event extension requires scmRTOS_SYSTEM_TICKS_ENABLE == 1"
#endif

namespace OS
{
    //--------------------------------------------------------------------------
    //
    //   generic_deferred_event
    //
    //   One-shot event: calls callback(object) after the timeout.
    //
    //   The callback runs in the process that called process_manager(), with
    //   the interrupts enabled and outside of any critical section. It may use
    //   any OS service, start/stop any event and destroy its own event. While
    //   it runs or waits, the callbacks of the other events are delayed.
    //
    //   All the members are non-blocking and callable from processes and ISRs
    //   alike (in an ISR: under TISRW, as usual).
    //
    class generic_deferred_event
    {
    public:
        typedef void (*callback_t)(void * object);

        explicit generic_deferred_event(callback_t callback, void * object = nullptr, timeout_t timeout = 0)
            : Next(nullptr)
            , Callback(callback)
            , Object(object)
            , Timeout(timeout)
            , Time_addon(0)
            , Is_running(false)
        {
        }

        // Stops the event; safe whether it is running or not.
        ~generic_deferred_event() { stop(); }

        // A running event is identified by its address in the list of events.
        generic_deferred_event(const generic_deferred_event &) = delete;
        generic_deferred_event & operator=(const generic_deferred_event &) = delete;

        // Start, or restart if running: the callback is called after the
        // timeout set by the constructor or by the last restart(timeout).
        // Timeout 0 means "as soon as possible".
        void start();
        void restart()              { start(); }

        // Set a new timeout and start.
        void restart(timeout_t timeout);

        // Stop, the callback will not be called. A callback that is being
        // executed at the moment is not interrupted.
        void stop();

        // Call the callback as soon as possible, whether the event is running
        // or not. The timeout set before is kept for the subsequent start().
        void force_event();

        // true from start until the callback call (false inside the callback)
        bool is_running() const     { return Is_running; }

        // System ticks since the start / until the expiration;
        // 0 if the event is not running.
        timeout_t time_elapsed() const;
        timeout_t time_remaining() const;

        // Body of the process that executes the callbacks. Must be called from
        // one and only one process.
        static NORETURN void process_manager();

    private:
        // Running events are linked in a list ordered by the expiration time.
        // Time_addon is the delay from the expiration of the previous event
        // (for the first event: from Prev_timestamp). Everything below is
        // accessed in a critical section only, except for reading Is_running.
        generic_deferred_event * volatile   Next;
        const callback_t                    Callback;
        void * const                        Object;
        timeout_t volatile                  Timeout;
        timeout_t volatile                  Time_addon;
        bool volatile                       Is_running;

        static generic_deferred_event * volatile    Head;
        static tick_count_t volatile                Prev_timestamp;     // the moment the list is actual for
        static TEventFlag                           Head_changed;       // wakes the process up

        // The caller must hold TCritSect.
        static void advance();
        static timeout_t remaining(const generic_deferred_event & event);
        void insert(timeout_t timeout);
        void remove();
    };

    //--------------------------------------------------------------------------
    //
    //   deferred_event
    //
    //   CRTP base for the classes that handle the event in their own member
    //   function:
    //
    //      class my_event : public OS::deferred_event<my_event>
    //      {
    //          friend OS::deferred_event<my_event>;    // if callback() is not public
    //          void callback();
    //      };
    //
    template<typename event_impl>
    class deferred_event : public generic_deferred_event
    {
    protected:
        explicit deferred_event(timeout_t timeout = 0)
            : generic_deferred_event(call_implementation, this, timeout)
        {
        }

        event_impl * implementation()               { return static_cast<event_impl *>(this); }
        event_impl const * implementation() const   { return static_cast<event_impl const *>(this); }

    private:
        static void call_implementation(void * object)
        {
            // back to the type the pointer was made from, and only then to the
            // derived one: their addresses may differ
            static_cast<deferred_event *>(object)->implementation()->callback();
        }
    };

}   // namespace OS
