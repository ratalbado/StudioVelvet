#pragma once

namespace lego {

// Free public servers that let two Studios find each other. Nobody needs an account for them.
//   wss://...  MQTT servers where the Studios leave each other encrypted messages. One is enough.
//   stun:...   tell a Studio its own address on the internet
// To use others, change this, or set "Servers" in collab.json or the environment variable
// LEGO_STUDIO_SERVERS. Both Studios need one in common. For testing there are also "direct:off"
// (never connect directly) and "local:off" (don't try addresses in the same network).
inline constexpr char kOnlineServers[] =
    "wss://broker.emqx.io:8084/mqtt "
    "wss://test.mosquitto.org:8081/mqtt "
    "stun:stun.cloudflare.com:3478 "
    "stun:stun.l.google.com:19302";

} // namespace lego
