#include "wmprotect_process.h"

#include <QMetaObject>

import std;

namespace wmprotect {
RunEvents on_thread_of(QObject* context, RunEvents events) {
	// The gate in `queued` drops calls that run after the Run is gone; Qt drops calls still queued when `context` is deleted.
	return queued(std::move(events), [context](std::function<void()> task) {
		QMetaObject::invokeMethod(context, std::move(task), Qt::QueuedConnection);
	});
}
}
