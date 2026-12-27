// Runs a function in Bluedroid's own task (BTU), where the stack's tables may be read without a lock.
#ifndef BT_TASK_H
#define BT_TASK_H
#include <stdint.h>

// From the pinned SDK (core 2.0.12, ESP-IDF 4.4.5): osi/thread.h and stack/btu.h, which are not public headers.
extern "C" void *btu_get_current_thread(void);
extern "C" bool osi_thread_post(void *thread, void (*func)(void *), void *context, int queueIndex, uint32_t timeoutMs);

// Never waits. False when Bluetooth is not up or its queue is full. `func` must be as short as a callback.
inline bool runInBluetooth(void (*func)(void *), void *context = nullptr) {
  void *thread = btu_get_current_thread();
  return thread != nullptr && osi_thread_post(thread, func, context, 0, 0);
}
#endif
