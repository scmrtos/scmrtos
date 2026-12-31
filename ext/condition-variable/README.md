TConditionVariable - condition variable
=======================================

([Русская версия](README_ru.md))

scmRTOS extension: a classic condition variable (an analog of
`std::condition_variable`) for waiting on a predicate over shared data
protected by an `OS::TMutex`.

The essential property of `wait()` is the atomicity of "release the mutex
and go to sleep": a notification from another process can neither slip
into the gap between the predicate check and the suspension nor get lost.
Without this atomicity, waiting for a predicate over a mutex is not
implementable at all (`TEventFlag` and `message` have no mutex).

A condition variable stores no state: notifications sent when there are
no waiters are lost. For a remembered notification use `TEventFlag`,
`message` or `channel` instead.

Naming follows `std::condition_variable` (`notify_one`/`notify_all`)
rather than POSIX (`signal`/`broadcast`): in scmRTOS the word "signal"
already means "wake ALL waiters" (`TEventFlag::signal`, `message::send`),
so the POSIX name here would be systematically misleading.

Wake-up order is not FIFO: `notify_one()` wakes the *highest priority*
waiter (`resume_next_ready()`) rather than the first one to enter the
wait (this is usual scmRTOS practice).

Integration
-----------

Regular scmRTOS mechanism: add

```cpp
#include "condition_variable.h"
```

to the project settings file `scmRTOS_extensions.h` - the extension then
becomes available in every translation unit that includes `scmRTOS.h`.
This does not remove the need to add the `ext/condition-variable`
directory to the project include path. The extension is a header-only
file, nothing has to be compiled.

`wait_for()` is available with `scmRTOS_SYSTEM_TICKS_ENABLE == 1` only
(the kernel global tick counter is required).

API
---

```cpp
class TConditionVariable {
    bool wait(TMutex& mx, timeout_t timeout = 0);  // false on timeout
    template<class P> void wait(TMutex& mx, P pred);            // until pred()==true
    template<class P> bool wait_for(TMutex& mx, P pred, timeout_t timeout); // until pred() or timeout

    void notify_one();        // wake the highest priority waiter
    void notify_all();        // wake all waiters
    void notify_one_isr();    // ISR versions
    void notify_all_isr();
};
```

- `wait(mx, timeout)` releases `mx`, sleeps until `notify_one()`/
  `notify_all()` (or until `timeout` expires) and **reacquires** `mx`
  before returning. Returns `false` on timeout; the mutex is held on
  return in both cases. `timeout == 0` means wait forever (scmRTOS
  convention).
- `wait(mx, pred)` - a `while(!pred()) wait(mx);` loop; the predicate is
  evaluated while holding the mutex.
- `wait_for(mx, pred, timeout)` - the same with an absolute deadline in
  kernel ticks: spurious wakeups do not extend the wait (the remaining
  time is recomputed), accuracy is 1 tick. Returns `true` when `pred()`
  became true. Note: unlike `wait()`, `timeout == 0` here means not
  "forever" but "do not wait": `pred()` is checked once and the result
  is returned immediately.
- `notify_one()`/`notify_all()` may be called without holding the mutex.
- Blocking `wait()` calls - from processes only; from ISRs use the
  `*_isr()` versions inside an `OS::TISRW` wrapper.
- The object is neither copyable nor movable: waiters are bound to the
  specific object and a copy would split the waiters map (all
  copy/move operations are deleted).

Rules of use
------------

- The predicate must be checked in a loop (the `wait(mx, pred)` /
  `wait_for(...)` forms do it themselves): spurious wakeups are legal -
  an external `wake_up()` is indistinguishable from a notification.
- All accesses to the guarded data - both reading (predicate check) and
  writing - must be done while holding the mutex; otherwise atomicity
  is gone.
- `wait()` must be called with the mutex held by the current process;
  calling it without ownership is undefined behavior.
- Waiters with *different* predicates on one condition variable:
  `notify_one()` may wake a process whose predicate is still false; it
  goes back to sleep and the notification is spent. Use `notify_all()`
  when waiters have different predicates.
- There is no priority inheritance (the same `OS::TMutex` limitation in
  scmRTOS): a woken high-priority process still waits for the mutex
  until its owner releases it.

Examples
--------

### Waiting for a non-empty buffer

```cpp
OS::TMutex mutex;
OS::TConditionVariable dataReady;

static uint8_t buf[16];          // shared buffer, protected by mutex
static uint8_t bufCount;

void consumer()                  // consumer process
{
    for(;;)
    {
        mutex.lock();
        dataReady.wait(mutex, []{ return bufCount != 0; });
        uint8_t byte = buf[--bufCount];
        mutex.unlock();

        process(byte);
    }
}

void producer(uint8_t byte)      // any producer process
{
    mutex.lock();
    buf[bufCount++] = byte;
    dataReady.notify_one();
    mutex.unlock();
}
```

### Bounded wait

```cpp
OS::TConditionVariable cv;

mutex.lock();
if(!cv.wait_for(mutex, []{ return state == READY; }, 1000))
{
    // 1000 ticks elapsed, state != READY; the mutex is still held
}
mutex.unlock();
```

### Waking up from an ISR

```cpp
OS::TConditionVariable cv;

extern "C" void EXTI0_IRQHandler()
{
    EXTI->PR = 1;
    OS::TISRW isr;
    cv.notify_one_isr();         // wakes the highest priority waiter
}
```

Note: an ISR cannot change the predicate under the mutex, so a predicate
influenced by an ISR must be a `volatile` quantity, and the waiter must
either use `wait()` with a timeout or otherwise guarantee the
"change the flag - send the notification" order with respect to entering
the wait.

Limitations
-----------

- `wait_for()` accuracy is 1 system timer tick; the deadline wraps
  together with the tick counter (safe for differences, as usual with
  unsigned arithmetic).
- `sizeof(TConditionVariable)` is a single `TProcessMap` (1/2/4 bytes
  depending on `scmRTOS_PROCESS_COUNT`).
