// Core Engine - playing together. One game is the host, the others join it; everybody sends messages, and every message reaches everyone else, in order and without loss.
#pragma once
#include "base/json.h"

namespace core::net {
struct Message { u32 from = 0; string name; Json data; }; // from the engine: "net.joined" (this game is in, from = its own number), "net.came", "net.left" (another player), "net.lost" (the connection is gone, data = why)
constexpr u32 Everyone = ~0u;
CORE_API bool host(u16 port = 7777, u32 most = 16);              // this game is the host and player 0; false = the port is taken
CORE_API void join(string_view address, u16 port = 7777);        // "192.168.1.5", "play.example.com"; takes a moment, then "net.joined" or "net.lost"
CORE_API void leave();                                           // also happens by itself when the game stops
CORE_API bool connected(); CORE_API bool hosting(); CORE_API u32 id(); // the own number: 0 is the host
CORE_API const vector<u32>& players();                           // the numbers of all players, the own one too
CORE_API void send(string_view name, const Json& data = {}, u32 to = Everyone); // never comes back to the sender
CORE_API const vector<Message>& messages();                      // what has arrived since the last frame
CORE_API string address();                                       // this computer in the local network, to show it to friends
void update();
} // namespace core::net
