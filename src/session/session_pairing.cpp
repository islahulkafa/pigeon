#include "session/session.hpp"

#include "protocol/message_codec.hpp"
#include "protocol/secure_channel.hpp"
#include "trust/pairing_code.hpp"

#include <chrono>
#include <format>

namespace pigeon {

void Session::CompletePairExchange(SecureChannel& channel, std::uint64_t req_id,
                                   const std::string& peer_name, const Fingerprint& remote_fp,
                                   std::optional<Endpoint> peer_ep) {
    const std::string code = FormatPairingCode(channel.HandshakeHash());
    auto slot = std::make_shared<PendingPairSlot>();
    {
        std::scoped_lock lock(state_mu_);
        pending_pair_slots_[req_id] = slot;
        pending_requests_.push_back(PendingRequestSnapshot{
            .request_id = req_id,
            .is_pair_request = true,
            .is_text_request = false,
            .trusted = false,
            .peer_name = peer_name,
            .peer_fingerprint = remote_fp,
            .handshake_hash = channel.HandshakeHash(),
            .pairing_code = code,
            .text_content = {},
            .manifest = {},
        });
        AppendLog(LogLevel::Info,
                  std::format("Pairing with '{}' - code {}", peer_name, code));
    }
    PublishSnapshot();

    bool local_accepted = false;
    {
        std::unique_lock lk(slot->mu);
        if (slot->cv.wait_for(lk, std::chrono::minutes(2), [&] { return slot->resolved; })) {
            local_accepted = slot->accepted;
        }
    }
    {
        std::scoped_lock lock(state_mu_);
        pending_pair_slots_.erase(req_id);
        std::erase_if(pending_requests_,
                      [&](const PendingRequestSnapshot& r) { return r.request_id == req_id; });
    }

    if (auto confirm_enc = EncodeMessage(PairConfirmMessage{.accepted = local_accepted});
        confirm_enc) {
        (void)channel.Send(*confirm_enc);
    }

    bool peer_accepted = false;
    if (local_accepted) {
        if (auto peer_frame = channel.Receive(); peer_frame.has_value()) {
            if (auto dec = DecodeMessage(*peer_frame); dec.has_value()) {
                if (const auto* pc = std::get_if<PairConfirmMessage>(&*dec)) {
                    peer_accepted = pc->accepted;
                }
            }
        }
    }

    {
        std::scoped_lock lock(state_mu_);
        if (local_accepted && peer_accepted && trust_store_) {
            (void)trust_store_->AddOrUpdate(remote_fp, peer_name, NowUnix());
            if (peer_ep.has_value() && peer_registry_) {
                peer_registry_->UpdatePeerIdentity(*peer_ep, remote_fp, peer_name,
                                                   DevicePlatform::Unknown,
                                                   std::chrono::steady_clock::now());
            }
            AppendLog(LogLevel::Info, std::format("Paired with '{}'", peer_name));
        } else {
            AppendLog(LogLevel::Info,
                      std::format("Pairing with '{}' cancelled or declined", peer_name));
        }
    }
    PublishSnapshot();
}

void Session::HandleIncomingPair(SecureChannel& channel, PairProposalMessage proposal,
                                 const Endpoint& remote_ep) {
    const std::uint64_t req_id = next_id_.fetch_add(1U, std::memory_order_relaxed);
    const Fingerprint remote_fp = channel.RemoteFingerprint();
    CompletePairExchange(channel, req_id, proposal.device_name, remote_fp, remote_ep);
}

Result<std::uint64_t> Session::RequestPair(const Endpoint& target, std::string peer_name,
                                           std::optional<Fingerprint> expected_fp) {
    if (!running_.load(std::memory_order_acquire) || !workers_) {
        return MakeError(ErrorCode::InvalidArgument, "Session is not running");
    }
    const std::uint64_t req_id = next_id_.fetch_add(1U, std::memory_order_relaxed);
    (void)workers_->Enqueue([this, req_id, target, peer_name, expected_fp]() {
        DeviceIdentity id;
        std::string local_name;
        {
            std::scoped_lock lock(state_mu_);
            id = identity_;
            local_name = settings_.device_name;
        }

        auto sock = NativeSocket::CreateTcp(target.ip.IsV6());
        if (!sock || !sock->Connect(target).has_value()) {
            {
                std::scoped_lock lock(state_mu_);
                AppendLog(LogLevel::Warning,
                          std::format("Failed to connect to '{}' for pairing", peer_name));
            }
            PublishSnapshot();
            return;
        }

        auto ch = SecureChannel::Handshake(std::move(*sock), NoiseRole::Initiator, id.keypair);
        if (!ch) {
            {
                std::scoped_lock lock(state_mu_);
                AppendLog(LogLevel::Warning,
                          std::format("Pair handshake failed: {}", ch.error().message));
            }
            PublishSnapshot();
            return;
        }

        const Fingerprint remote_fp = ch->RemoteFingerprint();
        if (expected_fp.has_value() && *expected_fp != Fingerprint{} && remote_fp != *expected_fp) {
            {
                std::scoped_lock lock(state_mu_);
                AppendLog(LogLevel::Warning,
                          "Pair aborted: peer identity key does not match QR fingerprint");
            }
            PublishSnapshot();
            return;
        }

        auto prop_enc = EncodeMessage(PairProposalMessage{.device_name = local_name});
        if (!prop_enc || !ch->Send(*prop_enc).has_value()) {
            return;
        }

        CompletePairExchange(*ch, req_id, peer_name, remote_fp, std::nullopt);
    });
    return req_id;
}

void Session::RespondPair(std::uint64_t request_id, bool accepted) {
    std::shared_ptr<PendingPairSlot> slot;
    {
        std::scoped_lock lock(state_mu_);
        if (auto it = pending_pair_slots_.find(request_id); it != pending_pair_slots_.end()) {
            slot = it->second;
        }
    }
    if (!slot) {
        return;
    }
    {
        std::scoped_lock lk(slot->mu);
        slot->accepted = accepted;
        slot->resolved = true;
    }
    slot->cv.notify_all();
}

} // namespace pigeon
