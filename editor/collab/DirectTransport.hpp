#pragma once

#include <memory>
#include <string>
#include <vector>

#include "editor/collab/NetTransport.hpp"

namespace velvet {

// ENet (UDP) straight to the host's IP address. Not encrypted.
class DirectTransport final : public NetTransport {
public:
    ~DirectTransport() override { Stop(NetCloseReason::Left); }

    bool Listen(uint16_t port, size_t maxPeers, std::string& error);
    bool Connect(const std::string& address, uint16_t port, std::string& error); // Result arrives as an event
    void Stop(NetCloseReason reason) override;

    static bool StartNetworking();
    static std::vector<std::string> LocalAddresses(); // This PC's IPv4 addresses

private:
    struct Impl;
    void Run(std::string connectAddress, uint16_t connectPort);
    std::shared_ptr<Impl> m_impl;
};

} // namespace velvet
