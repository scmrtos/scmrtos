//******************************************************************************
//*
//*     FULLNAME:  Single-Chip Microcontroller Real-Time Operating System
//*
//*     NICKNAME:  scmRTOS
//*
//*     PURPOSE:  Deferred event extension implementation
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

#include <deferred_event.h>

namespace OS
{
    static_assert(sizeof(tick_count_t) >= sizeof(timeout_t),
                  "scmRTOS deferred event extension: tick_count_t must not be narrower than timeout_t");

    // Head is initialized statically, so that the constructors of global
    // objects may start events. A signal given before the constructor of
    // Head_changed is lost, but the process looks through the list before
    // it waits for the first time.
    generic_deferred_event * volatile   generic_deferred_event::Head = nullptr;
    tick_count_t volatile               generic_deferred_event::Prev_timestamp = 0;
    TEventFlag                          generic_deferred_event::Head_changed;

    //--------------------------------------------------------------------------
    // Move the list to the current moment: subtract the time passed since
    // Prev_timestamp. Expired events get Time_addon == 0 and stay in the list
    // until the process takes them.
    void generic_deferred_event::advance()
    {
        const tick_count_t Now = get_tick_count();
        tick_count_t Elapsed = static_cast<tick_count_t>(Now - Prev_timestamp);     // the cast drops the integer promotion
        Prev_timestamp = Now;

        for(generic_deferred_event * Event = Head; Event && Elapsed; Event = Event->Next)
        {
            const timeout_t Addon = Event->Time_addon;
            if(Addon > Elapsed)
            {
                Event->Time_addon = static_cast<timeout_t>(Addon - Elapsed);
                return;
            }
            Elapsed = static_cast<tick_count_t>(Elapsed - Addon);
            Event->Time_addon = 0;
        }
    }

    //--------------------------------------------------------------------------
    timeout_t generic_deferred_event::remaining(const generic_deferred_event & event)
    {
        if(!event.Is_running)
            return 0;

        advance();

        timeout_t Sum = event.Time_addon;
        for(const generic_deferred_event * Event = Head; Event != &event; Event = Event->Next)
            Sum = static_cast<timeout_t>(Sum + Event->Time_addon);
        return Sum;
    }

    //--------------------------------------------------------------------------
    // Events that expire at the same moment keep the order of their start.
    // The process may get control right in signal(), so it must be the last.
    void generic_deferred_event::insert(timeout_t timeout)
    {
        if(!Callback)
            return;

        advance();

        generic_deferred_event * volatile * Link = &Head;
        generic_deferred_event * Following;
        while((Following = *Link) != nullptr && Following->Time_addon <= timeout)
        {
            timeout = static_cast<timeout_t>(timeout - Following->Time_addon);
            Link = &Following->Next;
        }

        if(Following)
            Following->Time_addon = static_cast<timeout_t>(Following->Time_addon - timeout);
        Next       = Following;
        Time_addon = timeout;
        Is_running = true;
        *Link      = this;

        if(Link == &Head)
            Head_changed.signal();
    }

    //--------------------------------------------------------------------------
    // The process is not waked up even if the first event is removed: it wakes
    // up at the time set before, finds nothing expired and goes on waiting.
    void generic_deferred_event::remove()
    {
        if(!Is_running)
            return;

        generic_deferred_event * volatile * Link = &Head;
        while(*Link != this)
            Link = &(*Link)->Next;

        generic_deferred_event * const Following = Next;
        if(Following)
            Following->Time_addon = static_cast<timeout_t>(Following->Time_addon + Time_addon);
        *Link      = Following;
        Next       = nullptr;
        Is_running = false;
    }

    //--------------------------------------------------------------------------
    void generic_deferred_event::start()
    {
        TCritSect cs;
        remove();
        insert(Timeout);
    }

    //--------------------------------------------------------------------------
    void generic_deferred_event::restart(timeout_t timeout)
    {
        TCritSect cs;
        remove();
        Timeout = timeout;
        insert(timeout);
    }

    //--------------------------------------------------------------------------
    void generic_deferred_event::stop()
    {
        TCritSect cs;
        remove();
    }

    //--------------------------------------------------------------------------
    void generic_deferred_event::force_event()
    {
        TCritSect cs;
        remove();
        insert(0);
    }

    //--------------------------------------------------------------------------
    timeout_t generic_deferred_event::time_remaining() const
    {
        TCritSect cs;
        return remaining(*this);
    }

    //--------------------------------------------------------------------------
    timeout_t generic_deferred_event::time_elapsed() const
    {
        TCritSect cs;
        return Is_running ? static_cast<timeout_t>(Timeout - remaining(*this)) : static_cast<timeout_t>(0);
    }

    //--------------------------------------------------------------------------
    void generic_deferred_event::process_manager()
    {
        for(;;)
        {
            callback_t Expired_callback;
            void *     Expired_object;

            {
                TCritSect cs;

                advance();

                generic_deferred_event * const First = Head;
                if(!First || First->Time_addon)
                {
                    // The delay is calculated and the wait begins in the same
                    // critical section: neither a tick nor an event started in
                    // between can be missed. Delay 0 - no events, wait for a start.
                    Head_changed.clear();
                    Head_changed.wait(First ? First->Time_addon : static_cast<timeout_t>(0));
                    continue;
                }

                Head              = First->Next;
                First->Next       = nullptr;
                First->Is_running = false;

                Expired_callback = First->Callback;
                Expired_object   = First->Object;
            }

            // First must not be used from here on: the event may be restarted
            // or destroyed.
            Expired_callback(Expired_object);
        }
    }

}   // namespace OS
