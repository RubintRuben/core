// Core Engine - job system. parallelFor() for frame work (caller participates), background() for asset work.
#pragma once
#include "base/base.h"

namespace core::jobs {
CORE_API void init();
CORE_API void shutdown();
CORE_API u32 workerCount(); // threads that take part in parallelFor, including the caller

CORE_API void parallelForImpl(u32 count, u32 grain, void (*fn)(void* ctx, u32 begin, u32 end), void* ctx);
// fn(begin, end) is called on ranges of up to `grain` items. Returns when all are done. Safe to nest (nested calls run inline).
template <class F> void parallelRange(u32 count, u32 grain, F&& fn) {
    if (count <= grain) { if (count) fn(0u, count); return; }
    parallelForImpl(count, grain, [](void* c, u32 b, u32 e) { (*static_cast<std::remove_reference_t<F>*>(c))(b, e); }, &fn);
}
template <class F> void parallelFor(u32 count, u32 grain, F&& fn) {
    parallelRange(count, grain, [&](u32 b, u32 e) { for (u32 i = b; i < e; i++) fn(i); });
}
// Runs on low priority background threads. Tasks may block and may use parallelFor.
CORE_API void background(std::function<void()> task);
CORE_API u32 backgroundPending();
CORE_API void hurry(bool on); // background tasks may use every core: while a game or a project loads
CORE_API void backgroundWait(); // blocks until every queued task finished
} // namespace core::jobs
