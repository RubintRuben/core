// Core Engine - named pipe server for the command line: one JSON command per line, one JSON answer per line.
#pragma once
#include "app/app.h"
#include <windows.h>
#include <mutex>
#include <thread>
#include <condition_variable>

namespace core {
struct App::RemoteServer {
    struct Request { string text; std::mutex m; std::condition_variable cv; string answer; bool done = false; }; std::mutex mutex; vector<std::shared_ptr<Request>> queue; std::atomic<bool> stop{false}; std::thread thread; string name = format("\\\\.\\pipe\\CoreEngine-%lu", GetCurrentProcessId());
    RemoteServer() { thread = std::thread([this] { run(); }); }
    ~RemoteServer() { stop = true; { std::lock_guard l(mutex); for (auto& q : queue) { std::lock_guard k(q->m); q->answer = "{\"ok\": false, \"error\": \"closing\"}"; q->done = true; q->cv.notify_all(); } } HANDLE h = CreateFileW(widen(name).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr); if (h != INVALID_HANDLE_VALUE) CloseHandle(h); thread.join(); }
    void run() {
        while (!stop) { HANDLE p = CreateNamedPipeW(widen(name).c_str(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 1 << 16, 1 << 16, 0, nullptr); if (p == INVALID_HANDLE_VALUE) return; if (!ConnectNamedPipe(p, nullptr) && GetLastError() != ERROR_PIPE_CONNECTED) { CloseHandle(p); continue; }
            string buf; char tmp[4096]; DWORD n; while (!stop && ReadFile(p, tmp, sizeof tmp, &n, nullptr) && n) { buf.append(tmp, n); size_t e; while ((e = buf.find('\n')) != string::npos) { auto q = std::make_shared<Request>(); q->text = buf.substr(0, e); buf.erase(0, e + 1); { std::lock_guard l(mutex); queue.push_back(q); } { std::unique_lock l(q->m); q->cv.wait(l, [&] { return q->done || stop; }); } q->answer += "\n"; DWORD w; if (!WriteFile(p, q->answer.data(), DWORD(q->answer.size()), &w, nullptr)) break; FlushFileBuffers(p); } } DisconnectNamedPipe(p); CloseHandle(p); }
    }
};
} // namespace core
