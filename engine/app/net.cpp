// Core Engine - playing together: TCP, looked at once per frame, no thread of its own. A packet: u32 length of the rest, u8 kind, u32 player, then "name\njson".
#include <winsock2.h>
#include <ws2tcpip.h>
#include "app/net.h"
#include "base/file.h"
#include <atomic>
#include <thread>
#pragma comment(lib, "ws2_32.lib")

namespace core::net {
namespace {
enum Kind : u8 { Say, Welcome, Came, Left, Alive }; constexpr u32 kHead = 9, kLongest = 4u << 20; constexpr size_t kMostWaiting = 32u << 20; constexpr f64 kSilence = 30; // a game that loads a level says nothing for a while
struct Peer { SOCKET s = INVALID_SOCKET; u32 id = 0; string in, out; f64 heard = 0, said = 0; string bad; };
SOCKET s_listen = INVALID_SOCKET; vector<std::unique_ptr<Peer>> s_peers; vector<Message> s_now, s_next; vector<u32> s_players; u32 s_id = 0, s_most = 0, s_last = 0; bool s_in = false; struct Way { SOCKET s = INVALID_SOCKET; std::atomic<int> state = 0; /* 1 = at the end, 2 = given up: whoever comes second closes the socket */ }; std::shared_ptr<Way> s_way; // no future: one that is still on its way would hold up the end of the game for ever
void wake() { static const int ok = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d); }(); if (ok) CORE_ERROR("net: no network (%d)", ok); }
void prepare(SOCKET s) { u_long on = 1; ioctlsocket(s, FIONBIO, &on); BOOL now = TRUE; setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&now), sizeof now); }
string packet(Kind k, u32 player, string_view body) { string p(kHead, '\0'); const u32 n = u32(body.size()) + 5; memcpy(p.data(), &n, 4); p[4] = char(k); memcpy(p.data() + 5, &player, 4); p += body; return p; }
void give(Peer& p, const string& bytes) { if (p.out.size() + bytes.size() > kMostWaiting) { p.bad = "too slow"; return; } p.out += bytes; }
void tell(string name, u32 from, Json data = {}) { s_next.push_back({from, std::move(name), std::move(data)}); }
void drop(size_t i) { const u32 who = s_peers[i]->id; closesocket(s_peers[i]->s); s_peers.erase(s_peers.begin() + ptrdiff_t(i)); std::erase(s_players, who); tell("net.left", who); for (auto& q : s_peers) give(*q, packet(Left, who, {})); }
void lost(const string& why) { leave(); tell("net.lost", 0, why); }
void transfer(Peer& p, f64 now) {
    char b[65536]; for (int k = 0; k < 64 && p.bad.empty(); k++) { const int n = recv(p.s, b, sizeof b, 0); if (n > 0) { p.in.append(b, size_t(n)); p.heard = now; if (n < int(sizeof b)) break; } else if (n == 0) p.bad = "closed"; else { if (WSAGetLastError() != WSAEWOULDBLOCK) p.bad = "broken"; break; } }
    if (now - p.heard > kSilence) p.bad = "no answer"; if (now - p.said > 2) { give(p, packet(Alive, 0, {})); p.said = now; }
}
void flush(Peer& p) { size_t at = 0; while (at < p.out.size() && p.bad.empty()) { const int n = ::send(p.s, p.out.data() + at, int(min(p.out.size() - at, size_t(1) << 20)), 0); if (n > 0) at += size_t(n); else { if (WSAGetLastError() != WSAEWOULDBLOCK) p.bad = "broken"; break; } } p.out.erase(0, at); }
void take(Peer& p, Kind k, u32 player, string_view body) {
    if (k == Alive) return; const bool server = s_listen != INVALID_SOCKET; if (k != Say) { if (server) { p.bad = "nonsense"; return; } if (k == Welcome) { s_id = player; s_in = true; s_players.clear(); const Json all = Json::parse(body); for (size_t i = 0; i < all.size(); i++) s_players.push_back(all[i].u()); tell("net.joined", player); } else if (k == Came) { s_players.push_back(player); tell("net.came", player); } else { std::erase(s_players, player); tell("net.left", player); } return; }
    const size_t cut = body.find('\n'); if (cut == string_view::npos || body.substr(0, 4) == "net.") { p.bad = "nonsense"; return; } // what comes from outside is never trusted
    if (server) { const u32 to = player; if (to != 0) { const string on = packet(Say, p.id, body); for (auto& q : s_peers) if (q->id != p.id && (to == Everyone || to == q->id)) give(*q, on); } if (to != 0 && to != Everyone) return; player = p.id; }
    string error; Json data = cut + 1 < body.size() ? Json::parse(body.substr(cut + 1), &error) : Json(); if (!error.empty()) { p.bad = "nonsense"; return; } tell(string(body.substr(0, cut)), player, std::move(data));
}
} // namespace

bool host(u16 port, u32 most) {
    leave(); wake(); SOCKET s = socket(AF_INET6, SOCK_STREAM, IPPROTO_TCP); DWORD only = 0; BOOL alone = TRUE; setsockopt(s, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char*>(&only), sizeof only); setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&alone), sizeof alone); sockaddr_in6 a{}; a.sin6_family = AF_INET6; a.sin6_port = htons(port);
    if (s == INVALID_SOCKET || bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) || listen(s, 16)) { CORE_WARN("net.host: port %u cannot be opened (%d)", u32(port), WSAGetLastError()); if (s != INVALID_SOCKET) closesocket(s); return false; }
    prepare(s); s_listen = s; s_most = max(most, 1u); s_last = s_id = 0; s_in = true; s_players = {0}; return true;
}
void join(string_view address, u16 port) {
    leave(); wake(); s_way = std::make_shared<Way>(); std::thread([way = s_way, name = string(address), port] {
        addrinfo hint{}, *list = nullptr; hint.ai_socktype = SOCK_STREAM; SOCKET found = INVALID_SOCKET; if (getaddrinfo(name.c_str(), format("%u", u32(port)).c_str(), &hint, &list)) list = nullptr;
        for (addrinfo* a = list; a && found == INVALID_SOCKET; a = a->ai_next) { SOCKET s = socket(a->ai_family, a->ai_socktype, a->ai_protocol); if (s == INVALID_SOCKET) continue; u_long on = 1; ioctlsocket(s, FIONBIO, &on); ::connect(s, a->ai_addr, int(a->ai_addrlen)); fd_set ok, no; FD_ZERO(&ok); FD_ZERO(&no); FD_SET(s, &ok); FD_SET(s, &no); timeval t{5, 0}; if (select(0, nullptr, &ok, &no, &t) == 1 && FD_ISSET(s, &ok)) found = s; else closesocket(s); }
        if (list) freeaddrinfo(list); way->s = found; if (way->state.exchange(1) == 2 && found != INVALID_SOCKET) closesocket(found); }).detach();
}
void leave() { for (auto& p : s_peers) { flush(*p); shutdown(p->s, SD_SEND); closesocket(p->s); } s_peers.clear(); if (s_listen != INVALID_SOCKET) closesocket(s_listen); s_listen = INVALID_SOCKET; if (s_way && s_way->state.exchange(2) == 1 && s_way->s != INVALID_SOCKET) closesocket(s_way->s); s_way.reset(); s_players.clear(); s_next.clear(); s_in = false; s_id = 0; }
bool connected() { return s_in; } bool hosting() { return s_listen != INVALID_SOCKET; } u32 id() { return s_id; } const vector<u32>& players() { return s_players; } const vector<Message>& messages() { return s_now; }
void send(string_view name, const Json& data, u32 to) {
    if (!s_in) return; if (name.empty() || name.find('\n') != string_view::npos || name.substr(0, 4) == "net.") { CORE_WARN("net.send: \"%s\" cannot be the name of a message", string(name).c_str()); return; } string body = string(name) + "\n"; if (!data.isNull()) body += data.dump(false); if (body.size() + 5 > kLongest) { CORE_WARN("net.send: \"%s\" has %zu bytes, 4 MB are allowed", string(name).c_str(), body.size()); return; }
    const string p = packet(Say, hosting() ? 0 : to, body); for (auto& q : s_peers) if (!hosting() || to == Everyone || to == q->id) give(*q, p);
}
string address() { wake(); string r = "127.0.0.1"; SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP); sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(9); inet_pton(AF_INET, "192.0.2.1", &a.sin_addr); int n = sizeof a; char b[64]; /* nothing is sent: this only asks which way a packet would go */ if (!::connect(s, reinterpret_cast<sockaddr*>(&a), sizeof a) && !getsockname(s, reinterpret_cast<sockaddr*>(&a), &n) && inet_ntop(AF_INET, &a.sin_addr, b, sizeof b)) r = b; closesocket(s); return r; }
void update() {
    const f64 now = timeSeconds(); if (s_way && s_way->state == 1) { const SOCKET s = s_way->s; s_way.reset(); if (s == INVALID_SOCKET) lost("nobody answers"); else { prepare(s); auto p = std::make_unique<Peer>(); p->s = s; p->heard = p->said = now; s_peers.push_back(std::move(p)); } }
    if (hosting()) for (SOCKET s; (s = accept(s_listen, nullptr, nullptr)) != INVALID_SOCKET;) { if (s_peers.size() + 1 >= s_most) { closesocket(s); continue; } prepare(s); auto p = std::make_unique<Peer>(); p->s = s; p->id = ++s_last; p->heard = p->said = now; for (auto& q : s_peers) give(*q, packet(Came, p->id, {})); s_players.push_back(p->id); Json all = Json::array(); for (u32 k : s_players) all.push(k); give(*p, packet(Welcome, p->id, all.dump(false))); tell("net.came", p->id); s_peers.push_back(std::move(p)); }
    for (auto& p : s_peers) { transfer(*p, now); size_t at = 0; while (p->bad.empty() || p->bad == "closed") { u32 n; if (p->in.size() - at < 4) break; memcpy(&n, p->in.data() + at, 4); if (n < 5 || n > kLongest) { p->bad = "nonsense"; break; } if (p->in.size() - at < 4 + size_t(n)) break; u32 who; memcpy(&who, p->in.data() + at + 5, 4); take(*p, Kind(u8(p->in[at + 4])), who, string_view(p->in).substr(at + kHead, n - 5)); at += 4 + size_t(n); } p->in.erase(0, at); }
    for (auto& p : s_peers) flush(*p); if (hosting()) { for (size_t i = s_peers.size(); i-- > 0;) if (!s_peers[i]->bad.empty()) drop(i); } else if (!s_peers.empty() && !s_peers[0]->bad.empty()) { const string why = s_peers[0]->bad; vector<Message> rest = std::move(s_next); lost(why); rest.insert(rest.end(), s_next.begin(), s_next.end()); s_next = std::move(rest); }
    s_now = std::move(s_next); s_next.clear();
}
} // namespace core::net
