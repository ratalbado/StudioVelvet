#pragma once

#include <memory>
#include <optional>
#include <string>

#include "editor/collab/NetTransport.hpp"

namespace velvet {

// Online sessions with a join code. No server of our own: the Studios find each other through public
// ones (see OnlineConfig.hpp) and then open a direct connection between the two PCs, without touching
// a router or firewall. If their networks do not allow that, the session goes through the public
// server, which is slow but works. Everything is encrypted with a key made from the code, which the
// servers never see. Interruptions are repaired without losing anything.
struct OnlineOptions {
    double noSuchCodeSeconds = 8.0;
    bool hostElection = false;
};

class OnlineTransport final : public NetTransport {
public:
    ~OnlineTransport() override { Stop(NetCloseReason::Left); }

    bool Host(const std::string& servers, const std::string& code, std::string& error, OnlineOptions options = {});
    bool Join(const std::string& servers, const std::string& code, std::string& error, OnlineOptions options = {}); // Result arrives as an event
    void Stop(NetCloseReason reason) override;

    static std::string MakeCode();                                  // "K7QF-2M9X"
    static std::optional<std::string> ReadCode(const std::string& text); // Forgives spaces, dashes and lower case

private:
    struct Impl;
    bool Start(const std::string& servers, const std::string& code, bool host, std::string& error, OnlineOptions options);
    void Run(std::string servers, std::string code, bool host, OnlineOptions options);
};

} // namespace velvet
