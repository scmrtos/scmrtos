deferred_event — deferred events, callbacks in a dedicated process
==================================================================

([Русская версия](README_ru.md))

A scmRTOS extension: an event object calls its callback once, after a given
number of ticks. The callbacks of all the events are executed one by one in a
single process created by the application. A callback is ordinary process code:
the interrupts are enabled and any OS service may be used.

Typical uses: switching sequences (blinking, beeping), communication timeouts,
debouncing, delayed switch-off - everything that would otherwise need a process
of its own.

How it differs from [`ext/timer`](../timer/README.md):

| | `TSoftwareTimer` | `deferred_event` |
| --- | --- | --- |
| The callback runs in | the system timer interrupt (standard integration) | a dedicated process |
| Allowed in the callback | short non-blocking operations only | any OS service |
| Price | the system timer hook | the priority and the stack of one process |
| Periodic mode | yes, the period does not drift | no: restart from the callback |
| Work on every tick | yes | no: the process sleeps until the nearest event |

Integration
-----------

1. Add the `ext/deferred-event` directory to the include paths and
   `deferred_event.cpp` to the list of compiled sources. The header may be
   included where it is needed or via `scmRTOS_extensions.h`.

2. Set `scmRTOS_SYSTEM_TICKS_ENABLE = 1` in `scmRTOS_CONFIG.h`.

3. Create the process that executes the callbacks in the application code and
   count it in `scmRTOS_PROCESS_COUNT`:

```cpp
#include <deferred_event.h>

typedef OS::process<OS::pr0, 1200> deferred_events_proc;

namespace OS
{
    template<>
    OS_PROCESS void deferred_events_proc::exec()
    {
        generic_deferred_event::process_manager();      // never returns
    }
}

deferred_events_proc Deferred_events_proc("Deferred events");
```

The name, the priority and the stack size do not matter to the extension. The
stack must be sufficient for the most demanding callback. The priority
determines how punctual the callbacks are: higher-priority processes delay them.

`process_manager()` must be called from exactly one process. Without it events
can be started, but the callbacks are not called.

API
---

```cpp
class generic_deferred_event {
    typedef void (*callback_t)(void* object);

    explicit generic_deferred_event(callback_t callback, void* object = nullptr, timeout_t timeout = 0);
    ~generic_deferred_event();          // stops the event

    void start();                       // start or restart with the timeout set before
    void restart();                     // same as start()
    void restart(timeout_t timeout);    // set a new timeout and start
    void stop();
    void force_event();                 // call the callback as soon as possible

    bool is_running() const;            // false inside the callback
    timeout_t time_elapsed() const;     // ticks since the start;         0 if not running
    timeout_t time_remaining() const;   // ticks until the expiration;    0 if not running

    static void process_manager();      // the process body, never returns
};

template<typename event_impl>
class deferred_event;                   // CRTP: calls event_impl::callback()
```

- All the members except `process_manager()` are non-blocking. They may be
  called from processes, from ISRs (under `TISRW`, as usual) and from callbacks.
- An event is one-shot. For periodic work the callback calls `restart()`; the
  new period is counted from that call, so delays accumulate.
- Timeout 0 means "as soon as possible". A callback that restarts its event with
  timeout 0 every time never yields the CPU to lower-priority processes.
- `force_event()` does not change the timeout: the next `start()` uses the one
  set before.
- An event with a null callback pointer does not start.
- Events that expire at the same moment are handled in the order of their start.
- Events may be started before `OS::run()`, including from constructors of
  global objects: they fire after the kernel starts.
- The object is non-copyable and non-movable: a running event is identified by
  its address.

Examples
--------

### Communication timeout

```cpp
static void on_link_timeout(void*) { link_lost(); }

OS::generic_deferred_event Link_timeout(on_link_timeout, nullptr, 250);

OS_INTERRUPT void uart_rx_isr()
{
    OS::TISRW isr;
    ...
    Link_timeout.restart();     // no callback while the data keep coming
}
```

### A class with its own handler

```cpp
class led : public OS::deferred_event<led>
{
    typedef OS::deferred_event<led> base;
    friend base;                // needed if callback() is not public

public:
    void flash() { Pin.on(); restart(30); }

private:
    void callback() { Pin.off(); }
};
```

A LED with single and double blinks is a runnable sample:
`sample-projects/samples/linux/gcc/4-deferred-event` in the sample projects
repository.

Data shared by a callback and other code
----------------------------------------

A callback runs outside of any critical section: ISRs and higher-priority
processes may interrupt it, and it preempts lower-priority ones. Protect the
data shared with other code as usual, with a mutex or a critical section.

Another context may restart or stop the event between its expiration and the
callback; this does not cancel the call that is already under way. If it
matters, check the state under the same protection that it is changed under:

```cpp
void led::start_sequence(state s)
{
    TCritSect cs;
    State = s;
    turn_on(BLINK_ON_TIME);     // calls restart()
}

void led::callback()
{
    TCritSect cs;
    if(is_running())            // restarted already, this call is out of date
        return;
    ...
}
```

`TCritSect` in the first line makes the whole callback indivisible. Such a
callback must be short and must not call blocking services.

Notes
-----

- A callback that waits or works for a long time delays the other callbacks but
  does not disturb their timing.
- `stop()` and the destructor do not wait for a callback that is being executed.
  Do not destroy an object whose callback may be running at the moment. A
  callback may destroy its own event if it does not touch it afterwards.
- If an object of a derived class can be destroyed while its event is running,
  call `stop()` in its destructor: the destructor of the base class runs after
  the members of the derived class are gone.
- Time is counted in whole ticks, as in `OS::sleep()`: timeout N expires at the
  N-th tick after the start, so it may be shorter than N periods by a fraction
  of a tick.
- Running events are linked in a list ordered by the expiration time. Starting
  and stopping search it with the interrupts disabled, O(n) of the number of
  running events. Stopped events cost nothing.
- `tick_count_t` must not be narrower than `timeout_t` (checked at compile
  time). If they have the same width, the sum of the timeout and the possible
  delay of the process must not exceed the range of the type.
- Memory on Cortex-M4 (GCC 13, `-Os`): about 0.5 KiB of code, 16 bytes of RAM
  and 20 bytes per event, not counting the process.
- C++11 is sufficient.
