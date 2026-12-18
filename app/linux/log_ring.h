// okarina-linux's log (app_log.h): app_log puts each line into a ring in memory and a thread of
// its own writes the ring to stderr, because a write to the card can take long. On the RG DS Plus
// single seconds with 14 to 267 ms in the log's writes were seen on the render thread
// (docs/open-points.md, point 16).
//
// - app_log takes no lock and never waits. It may be called from any thread, not from a signal
//   handler.
// - Every line is written whole by one write(), in the order the calls took their place in the
//   ring.
// - A line the ring has no room for is dropped and counted. "log: N lines dropped here" stands at
//   the gap once there is room again. Part of the ring is kept for the lines that start with
//   "END ": play.sh and accept.py read the run's verdict there.
// - The ring is emptied before the process ends: by exit() and main's return, and by the signals
//   that end it (log_ring.cpp, kSignals). SIGKILL loses what the thread has not written yet, and
//   so does a stack overflow (the handler has no stack of its own).
#ifndef APP_LINUX_LOG_RING_H
#define APP_LINUX_LOG_RING_H

#include <stddef.h>

namespace log_ring {

// 128 KB: the Plus's kokiri replay with --profile 1 logs 315 KB in 336 s (2026-12-18), so this is
// about two minutes of a measured run.
constexpr size_t kBytes = 128 * 1024;
constexpr size_t kEndBytes = 16 * 1024;  // of them, only for lines that start with "END "
constexpr size_t kMaxLine = 4096;        // a longer line is cut, its newline included

// Starts the thread that writes to `fd`, and has exit() and the ending signals empty the ring.
// Once per process. Before it, and when the thread cannot be made (false), app_log writes the line
// itself.
bool start(int fd);

// Waits until every line logged before the call is written, at most `timeout_ms` (-1: no limit).
// False when the time ran out.
bool flush(int timeout_ms = -1);

}  // namespace log_ring

#endif  // APP_LINUX_LOG_RING_H
