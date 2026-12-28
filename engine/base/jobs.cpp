#include "base/jobs.h"
#include <thread>
#include <mutex>
#include <condition_variable>
#include <deque>
#include <immintrin.h>
#include <windows.h>
#include <objbase.h>

namespace core::jobs {
struct Batch {
    void (*fn)(void*, u32, u32) = nullptr;
    void* ctx = nullptr;
    u32 count = 0, grain = 1;
    alignas(64) std::atomic<u32> next{0};
    alignas(64) std::atomic<u32> done{0};
    std::atomic<u32> users{0};
    void run() {
        for (;;) {
            u32 b = next.fetch_add(grain, std::memory_order_relaxed);
            if (b >= count) return;
            u32 e = std::min(b + grain, count);
            fn(ctx, b, e);
            done.fetch_add(e - b, std::memory_order_release);
        }
    }
};

static vector<std::thread> s_workers, s_bg;
static std::mutex s_mutex, s_bgMutex;
static std::condition_variable s_cv, s_bgCv, s_bgIdle;
static vector<Batch*> s_batches;             // active batches, usually 0..2
static std::atomic<u32> s_epoch{0};
static std::deque<std::function<void()>> s_tasks;
static u32 s_running = 0;
static bool s_quit = false;
static thread_local u32 t_depth = 0;

static void workerMain(u32 i) {
    SetThreadDescription(GetCurrentThread(), format("core worker %u", i).size() ? widen(format("core worker %u", i)).c_str() : L"");
    u32 seen = 0;
    for (;;) {
        // Spin briefly: frame work arrives in bursts and a futex round trip costs more than the gap
        for (int k = 0; k < 2000 && s_epoch.load(std::memory_order_acquire) == seen && !s_quit; k++) _mm_pause();
        Batch* b = nullptr;
        {
            std::unique_lock lock(s_mutex);
            s_cv.wait(lock, [&] {
                if (s_quit) return true;
                for (Batch* c : s_batches) if (c->next.load(std::memory_order_relaxed) < c->count) { b = c; b->users++; return true; }
                seen = s_epoch.load();
                return false;
            });
            if (!b) return;
        }
        t_depth++; b->run(); t_depth--;
        b->users.fetch_sub(1, std::memory_order_release);
    }
}
static u32 s_bgLimit = 2;
static void backgroundMain(u32 i) {
    SetThreadDescription(GetCurrentThread(), widen(format("core background %u", i)).c_str());
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED); // WIC and shell calls
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock lock(s_bgMutex);
            s_bgCv.wait(lock, [] { return s_quit || (!s_tasks.empty() && s_running < s_bgLimit); });
            if (s_quit) break;
            task = std::move(s_tasks.front()); s_tasks.pop_front(); s_running++;
        }
        task();
        { std::lock_guard lock(s_bgMutex); s_running--; }
        s_bgIdle.notify_all();
    }
    CoUninitialize();
}

void init() {
    if (!s_workers.empty()) return;
    s_quit = false;
    u32 hw = std::max(2u, std::thread::hardware_concurrency());
    for (u32 i = 0; i + 1 < hw; i++) s_workers.emplace_back(workerMain, i);
    s_bgLimit = std::max(2u, hw / 3); for (u32 i = 0; i < std::max(2u, hw - 1); i++) s_bg.emplace_back(backgroundMain, i); // a third of them works while a game runs, all of them while somebody waits: hurry()
}
void shutdown() {
    { std::scoped_lock l(s_mutex, s_bgMutex); s_quit = true; s_tasks.clear(); }
    s_cv.notify_all(); s_bgCv.notify_all();
    for (auto& t : s_workers) t.join();
    for (auto& t : s_bg) t.join();
    s_workers.clear(); s_bg.clear();
}
u32 workerCount() { return u32(s_workers.size()) + 1; }

void parallelForImpl(u32 count, u32 grain, void (*fn)(void*, u32, u32), void* ctx) {
    if (t_depth > 0 || s_workers.empty()) { fn(ctx, 0, count); return; }
    Batch b; b.fn = fn; b.ctx = ctx; b.count = count; b.grain = std::max(1u, grain);
    { std::lock_guard lock(s_mutex); s_batches.push_back(&b); s_epoch.fetch_add(1, std::memory_order_release); }
    s_cv.notify_all();
    t_depth++; b.run(); t_depth--;
    { std::lock_guard lock(s_mutex); std::erase(s_batches, &b); }
    while (b.done.load(std::memory_order_acquire) < count || b.users.load(std::memory_order_acquire) > 0) _mm_pause();
}
void hurry(bool on) { const u32 n = on ? u32(s_bg.size()) : std::max(2u, u32(s_bg.size() + 1) / 3); std::lock_guard lock(s_bgMutex); if (n == s_bgLimit) return; s_bgLimit = n; s_bgCv.notify_all(); }
void background(std::function<void()> task) {
    { std::lock_guard lock(s_bgMutex); s_tasks.push_back(std::move(task)); }
    s_bgCv.notify_one();
}
u32 backgroundPending() { std::lock_guard lock(s_bgMutex); return u32(s_tasks.size()) + s_running; }
void backgroundWait() { std::unique_lock lock(s_bgMutex); s_bgIdle.wait(lock, [] { return s_tasks.empty() && s_running == 0; }); }
} // namespace core::jobs
