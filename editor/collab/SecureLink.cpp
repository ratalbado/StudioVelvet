#include "editor/collab/SecureLink.hpp"

#include <algorithm>
#include <utility>

namespace velvet {

namespace {

constexpr size_t kHeader = 8; // The packet's number
constexpr uint64_t kLive = uint64_t(1) << 63;

Cipher::Nonce NonceOf(uint64_t count) {
    Cipher::Nonce nonce{};
    std::memcpy(nonce.data() + 4, &count, sizeof(count));
    return nonce;
}

uint32_t Milliseconds(double now) { return static_cast<uint32_t>(static_cast<uint64_t>(now * 1000.0)); }

} // namespace

void SecureLink::Seal(ByteWriter& content, std::vector<Bytes>& packets, bool live) {
    const uint64_t count = ++m_sendCount[live] | (live ? kLive : 0);
    Bytes packet(kHeader);
    std::memcpy(packet.data(), &count, sizeof(count));
    if (m_send.Seal(NonceOf(count), content.Take(), packet)) packets.push_back(std::move(packet));
}

void SecureLink::Send(const Bytes& message) {
    for (size_t at = 0; at < message.size(); at += kSegment) {
        const size_t size = std::min(kSegment, message.size() - at);
        Segment s;
        s.data.assign(message.begin() + static_cast<std::ptrdiff_t>(at), message.begin() + static_cast<std::ptrdiff_t>(at + size));
        s.last = at + size == message.size();
        m_out.push_back(std::move(s));
    }
}

void SecureLink::SendLive(const Bytes& message, std::vector<Bytes>& packets) {
    ByteWriter w;
    w.Number(Kind::Live).Raw(message.data(), message.size());
    Seal(w, packets, true);
}

void SecureLink::SendBye(NetCloseReason reason, std::vector<Bytes>& packets) {
    ByteWriter w;
    w.Number(Kind::Bye).Number(reason);
    Seal(w, packets);
}

void SecureLink::Resume(double now) {
    m_onTheWay = m_onTheWayBytes = 0;
    m_lastProgress = now;
    m_nextPing = 0.0;
    m_sendAgain = true;
    m_lastSendAgain = now;
}

void SecureLink::Pump(double now, size_t room, std::vector<Bytes>& packets) {
    if (std::exchange(m_sendAgain, false)) {
        ByteWriter w;
        w.Number(Kind::SendAgain).Number(m_next);
        Seal(w, packets);
    }
    if (m_pong) {
        ByteWriter w;
        w.Number(Kind::Pong).Number(*std::exchange(m_pong, std::nullopt));
        Seal(w, packets);
    }
    if (now >= m_nextPing) {
        m_nextPing = now + 2.0;
        ByteWriter w;
        w.Number(Kind::Ping).Number(Milliseconds(now));
        Seal(w, packets);
    }

    // Nothing confirmed for long: assume it got lost
    if (m_onTheWay > 0 && now - m_lastProgress > std::max(4.0, m_ping * 0.004)) {
        m_onTheWay = m_onTheWayBytes = 0;
        m_lastProgress = now;
    }
    size_t used = 0;
    while (m_onTheWay < m_out.size() && m_onTheWayBytes < kWindow && used < room) {
        if (m_onTheWay == 0) m_lastProgress = now;
        const Segment& s = m_out[m_onTheWay];
        ByteWriter w;
        w.Number(Kind::Data).Number(m_next).Number(m_outFirst + static_cast<uint32_t>(m_onTheWay)).Bool(s.last).Raw(s.data.data(), s.data.size());
        Seal(w, packets);
        ++m_onTheWay;
        m_onTheWayBytes += s.data.size();
        used += s.data.size();
        m_confirm = false; // Included
        m_unconfirmedIn = 0;
    }
    if (m_confirm && (m_unconfirmedIn >= 4 * kSegment || now >= m_confirmAt)) {
        m_confirm = false;
        m_unconfirmedIn = 0;
        ByteWriter w;
        w.Number(Kind::Confirm).Number(m_next);
        Seal(w, packets);
    }
}

size_t SecureLink::Confirm(uint32_t next, double now) {
    const uint32_t count = next - m_outFirst;
    if (count == 0 || count > m_out.size()) return 0; // Old news
    size_t bytes = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const size_t size = m_out.front().data.size();
        bytes += size;
        if (m_onTheWay > 0) { --m_onTheWay; m_onTheWayBytes -= size; }
        m_out.pop_front();
    }
    m_outFirst = next;
    m_lastProgress = now;
    return bytes;
}

void SecureLink::Receive(std::span<const uint8_t> packet, double now, Incoming& result) {
    if (packet.size() < kHeader) return;
    uint64_t count = 0;
    std::memcpy(&count, packet.data(), sizeof(count));
    uint64_t& newest = m_receiveCount[count >> 63];
    if (count <= newest) return; // A copy of an old packet
    const auto content = m_receive.Open(NonceOf(count), packet.subspan(kHeader));
    if (!content) return;
    newest = count;
    m_lastHeard = now;

    ByteReader in(*content);
    switch (in.Number<Kind>()) {
        case Kind::Data: {
            const auto confirmed = in.Number<uint32_t>(), number = in.Number<uint32_t>();
            const bool last = in.Bool();
            const auto data = in.Rest();
            if (!in.Ok()) return;
            result.confirmed += Confirm(confirmed, now);
            if (!m_confirm) { m_confirm = true; m_confirmAt = now + 0.03; }
            m_unconfirmedIn += data.size();
            if (number != m_next) {
                const bool missing = static_cast<int32_t>(number - m_next) > 0; // Else we have it already
                if (missing && now - m_lastSendAgain > std::max(0.5, m_ping * 0.0015)) { m_sendAgain = true; m_lastSendAgain = now; }
                return;
            }
            ++m_next;
            if (m_partial.size() + data.size() > NetTransport::kMaxMessage) { result.bye = NetCloseReason::BadData; return; }
            m_partial.insert(m_partial.end(), data.begin(), data.end());
            if (last) result.messages.push_back(std::exchange(m_partial, {}));
            return;
        }
        case Kind::Live: {
            const auto data = in.Rest();
            result.messages.emplace_back(data.begin(), data.end());
            return;
        }
        case Kind::Confirm:
            result.confirmed += Confirm(in.Number<uint32_t>(), now);
            return;
        case Kind::SendAgain: {
            const auto from = in.Number<uint32_t>();
            if (!in.Ok() || from - m_outFirst > m_out.size()) return;
            result.confirmed += Confirm(from, now);
            m_onTheWay = m_onTheWayBytes = 0;
            m_lastProgress = now;
            return;
        }
        case Kind::Ping:
            m_pong = in.Number<uint32_t>();
            return;
        case Kind::Pong: {
            const uint32_t took = Milliseconds(now) - in.Number<uint32_t>();
            if (in.Ok() && took < 60000) m_ping = m_ping == 0 ? std::max(1u, took) : (m_ping * 3 + took) / 4;
            return;
        }
        case Kind::Bye:
            result.bye = in.Number<NetCloseReason>();
            return;
    }
}

} // namespace velvet
