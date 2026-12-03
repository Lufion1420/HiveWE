#pragma once

#include <QObject>

import WmProtectProcess;

/// The wmprotect runner (`src/base/wmprotect_process.ixx`) for Qt windows.
namespace wmprotect {
/// The same events, called on the thread of `context` (the GUI thread for a window) instead of a thread of the run (`queued`). Calls
/// that run after the Run was destroyed are dropped, also those queued before. Rule for the raw pointer: `context` must outlive the Run
/// and the Run must be destroyed on `context`'s thread, for example by making the Run a member of `context`. A QPointer would not help:
/// it cannot be read safely on the run's thread while `context` is deleted on its own.
RunEvents on_thread_of(QObject* context, RunEvents events);
}
