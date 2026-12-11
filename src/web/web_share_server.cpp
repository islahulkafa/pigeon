#include "web/web_share_server.hpp"

#include "crypto/random.hpp"
#include "crypto/sha256.hpp"
#include "protocol/path_sanitizer.hpp"
#include "web/http_codec.hpp"
#include "web/web_share_html.hpp"
#include "web/zip_stream.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <format>

namespace pigeon {
namespace {

constexpr std::size_t kMaxHttpHeaderBytes = 32U * 1024U;
constexpr std::size_t kStreamChunkBytes = 64U * 1024U;
constexpr std::uint32_t kMaxPinAttempts = 10U;

[[nodiscard]] std::string RandomHex128() {
    std::array<std::uint8_t, 16> raw{};
    (void)FillRandom(raw);
    std::string out;
    out.reserve(32U);
    for (const std::uint8_t b : raw) {
        std::format_to(std::back_inserter(out), "{:02x}", b);
    }
    return out;
}

[[nodiscard]] std::string RandomPin4() {
    std::array<std::uint8_t, 4> raw{};
    (void)FillRandom(raw);
    const std::uint32_t v =
        (static_cast<std::uint32_t>(raw[0]) | (static_cast<std::uint32_t>(raw[1]) << 8U) |
         (static_cast<std::uint32_t>(raw[2]) << 16U) |
         (static_cast<std::uint32_t>(raw[3]) << 24U)) %
        10000U;
    return std::format("{:04d}", v);
}

[[nodiscard]] bool ConstantTimeStringEq(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    const auto ua =
        std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(a.data()), a.size());
    const auto ub =
        std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(b.data()), b.size());
    return ConstantTimeEqual(ua, ub);
}

[[nodiscard]] Result<void> SendAll(NativeSocket& sock, std::span<const std::uint8_t> data) {
    std::size_t sent = 0;
    while (sent < data.size()) {
        const auto slice = std::span<const std::byte>(
            reinterpret_cast<const std::byte*>(data.data() + sent), data.size() - sent);
        auto res = sock.Send(slice);
        if (!res) {
            return std::unexpected(res.error());
        }
        if (res->closed || res->bytes == 0U) {
            return MakeError(ErrorCode::NetworkError, "Peer closed HTTP socket during write");
        }
        sent += res->bytes;
    }
    return {};
}

[[nodiscard]] Result<void> SendText(NativeSocket& sock, std::string_view text) {
    return SendAll(sock, std::span<const std::uint8_t>(
                             reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

void SendSimpleResponse(NativeSocket& sock, std::string_view status, std::string_view content_type,
                        std::string_view body, std::string_view extra_headers = {}) {
    const std::string_view csp =
        content_type.starts_with("text/html")
            ? std::string_view(
                  "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; "
                  "script-src 'unsafe-inline'; connect-src 'self'; frame-ancestors 'none'\r\n")
            : std::string_view{};
    const std::string hdr = std::format(
        "HTTP/1.1 {}\r\n"
        "Content-Type: {}\r\n"
        "Content-Length: {}\r\n"
        "Cache-Control: no-store\r\n"
        "X-Content-Type-Options: nosniff\r\n"
        "Referrer-Policy: no-referrer\r\n"
        "X-Robots-Tag: noindex, nofollow\r\n"
        "X-Frame-Options: DENY\r\n"
        "{}"
        "Connection: close\r\n"
        "{}\r\n",
        status, content_type, body.size(), csp, extra_headers);
    if (SendText(sock, hdr).has_value() && !body.empty()) {
        (void)SendText(sock, body);
    }
}

[[nodiscard]] bool EqualsIgnoreCaseAscii(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        const char ca = (a[i] >= 'A' && a[i] <= 'Z') ? static_cast<char>(a[i] - 'A' + 'a') : a[i];
        const char cb = (b[i] >= 'A' && b[i] <= 'Z') ? static_cast<char>(b[i] - 'A' + 'a') : b[i];
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] std::int64_t SteadyNowMs() noexcept {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

} // namespace

WebShareServer::~WebShareServer() noexcept { Stop(); }

Result<void> WebShareServer::Start(WebShareConfig config) {
    Stop();

    auto sock = NativeSocket::CreateTcp(false);
    if (!sock) {
        return std::unexpected(sock.error());
    }
    (void)sock->SetReuseAddr(true);
    (void)sock->SetNonBlocking(true);
    const IpAddress bind_ip =
        config.loopback_only ? IpAddress::LoopbackV4() : IpAddress::AnyV4();
    if (auto b = sock->Bind(Endpoint{bind_ip, 0}); !b) {
        return std::unexpected(b.error());
    }
    if (auto l = sock->Listen(32); !l) {
        return std::unexpected(l.error());
    }
    auto local_ep = sock->LocalEndpoint();
    if (!local_ep) {
        return std::unexpected(local_ep.error());
    }

    auto poller = Poller::Create();
    if (!poller) {
        return std::unexpected(poller.error());
    }
    if (auto p = poller->Add(sock->NativeHandle(), PollEvents::Read); !p) {
        return std::unexpected(p.error());
    }

    {
        std::scoped_lock lock(mu_);
        config_ = std::move(config);
        token_ = RandomHex128();
        pin_ = config_.require_pin ? RandomPin4() : std::string{};
        cookie_secret_ = RandomHex128();
        port_ = local_ep->port;
        listener_ = std::move(*sock);
        poller_ = std::move(*poller);
        workers_ = std::make_unique<ThreadPool>(4U);
    }

    failed_pin_attempts_.store(0U, std::memory_order_release);
    files_served_.store(0U, std::memory_order_release);
    files_received_.store(0U, std::memory_order_release);
    bytes_transferred_.store(0U, std::memory_order_release);
    TouchActivity();
    stop_flag_.store(false, std::memory_order_release);
    running_.store(true, std::memory_order_release);

    accept_thread_ = std::jthread([this](std::stop_token st) { AcceptLoop(st); });
    return {};
}

void WebShareServer::Stop() noexcept {
    stop_flag_.store(true, std::memory_order_release);
    const bool was_running = running_.exchange(false, std::memory_order_acq_rel);
    if (accept_thread_.joinable()) {
        accept_thread_.request_stop();
        poller_.WakeUp();
        accept_thread_.join();
    }
    if (workers_) {
        workers_->Shutdown();
        workers_.reset();
    }
    listener_.Close();
    if (was_running) {
        NotifyChanged();
    }
}

WebShareStatus WebShareServer::Status() const {
    std::scoped_lock lock(mu_);
    std::uint64_t total_bytes = 0;
    for (const auto& item : config_.items) {
        total_bytes += item.size;
    }
    return WebShareStatus{
        .running = running_.load(std::memory_order_acquire),
        .mode = config_.mode,
        .port = port_,
        .token = token_,
        .pin = pin_,
        .require_pin = config_.require_pin,
        .file_count = config_.items.size(),
        .total_bytes = total_bytes,
        .files_served = files_served_.load(std::memory_order_acquire),
        .files_received = files_received_.load(std::memory_order_acquire),
        .bytes_transferred = bytes_transferred_.load(std::memory_order_acquire),
    };
}

std::string WebShareServer::BuildUrl(std::string_view host_ip) const {
    std::scoped_lock lock(mu_);
    if (port_ == 0U || token_.empty()) {
        return {};
    }
    return std::format("http://{}:{}/{}/", host_ip, port_, token_);
}

std::string WebShareServer::BuildPublicUrl(std::string_view public_origin) const {
    std::scoped_lock lock(mu_);
    if (public_origin.empty() || token_.empty()) {
        return {};
    }
    while (!public_origin.empty() && public_origin.back() == '/') {
        public_origin.remove_suffix(1U);
    }
    return std::format("{}/{}/", public_origin, token_);
}

void WebShareServer::TouchActivity() noexcept {
    last_activity_ms_.store(SteadyNowMs(), std::memory_order_release);
}

void WebShareServer::NotifyChanged() noexcept {
    std::function<void()> cb;
    {
        std::scoped_lock lock(mu_);
        cb = config_.on_status_changed;
    }
    if (cb) {
        cb();
    }
}

bool WebShareServer::IsAuthorized(std::string_view cookie_hdr) const noexcept {
    if (!config_.require_pin) {
        return true;
    }
    const std::string_view val = ExtractCookieValue(cookie_hdr, "pigeon_ws");
    return !val.empty() && ConstantTimeStringEq(val, cookie_secret_);
}

void WebShareServer::AcceptLoop(std::stop_token stop_token) {
    while (!stop_token.stop_requested() && running_.load(std::memory_order_acquire)) {
        const std::int64_t idle_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(config_.idle_timeout).count();
        if (idle_ms > 0 && (SteadyNowMs() - last_activity_ms_.load(std::memory_order_acquire)) >= idle_ms) {
            running_.store(false, std::memory_order_release);
            NotifyChanged();
            break;
        }

        auto events = poller_.Poll(std::chrono::milliseconds(500));
        if (!events) {
            continue;
        }
        for (const auto& ev : *events) {
            if (ev.handle != listener_.NativeHandle()) {
                continue;
            }
            while (running_.load(std::memory_order_acquire)) {
                auto acc = listener_.Accept();
                if (!acc || !acc->has_value()) {
                    break;
                }
                auto sock_ptr = std::make_shared<NativeSocket>(std::move((*acc)->first));
                if (workers_) {
                    (void)workers_->Enqueue([this, sock_ptr]() {
                        HandleClient(std::move(*sock_ptr));
                    });
                }
            }
        }
    }
}

void WebShareServer::HandleClient(NativeSocket sock) {
    (void)sock.SetNonBlocking(false);
    (void)sock.SetNoDelay(true);
    (void)sock.SetRecvTimeout(std::chrono::seconds(30));
    (void)sock.SetSendTimeout(std::chrono::seconds(30));

    std::string raw;
    raw.reserve(4096U);
    std::size_t hdr_end = std::string::npos;
    std::array<std::byte, 4096> rx_buf{};
    while (raw.size() < kMaxHttpHeaderBytes) {
        auto got = sock.Recv(rx_buf);
        if (!got || got->closed || got->bytes == 0U) {
            return;
        }
        raw.append(reinterpret_cast<const char*>(rx_buf.data()), got->bytes);
        hdr_end = raw.find("\r\n\r\n");
        if (hdr_end != std::string::npos) {
            break;
        }
    }
    if (hdr_end == std::string::npos) {
        SendSimpleResponse(sock, "431 Request Header Fields Too Large", "text/plain",
                           "Headers too large");
        return;
    }

    const auto head = ParseHttpRequestHead(std::string_view(raw).substr(0U, hdr_end + 4U));
    if (!head.has_value()) {
        SendSimpleResponse(sock, "400 Bad Request", "text/plain", "Bad request");
        return;
    }

    const std::string prefix = "/" + token_;
    if (!head->path.starts_with(prefix) ||
        (head->path.size() > prefix.size() && head->path[prefix.size()] != '/')) {
        SendSimpleResponse(sock, "404 Not Found", "text/plain", "Not found");
        return;
    }
    TouchActivity();

    const std::string_view sub = std::string_view(head->path).substr(prefix.size());
    const std::string_view trailing_body = std::string_view(raw).substr(hdr_end + 4U);

    if (head->method == "POST" && sub == "/auth") {
        if (failed_pin_attempts_.load(std::memory_order_acquire) >= kMaxPinAttempts) {
            SendSimpleResponse(
                sock, "429 Too Many Requests", "text/html; charset=utf-8",
                detail::RenderPageShell("Pigeon", "<h1>Too many attempts</h1><p class=\"err\">"
                                                  "Too many incorrect PIN attempts.</p>"));
            return;
        }
        std::string form(trailing_body);
        if (head->content_length.has_value() && *head->content_length <= 1024U) {
            while (form.size() < *head->content_length) {
                auto got = sock.Recv(rx_buf);
                if (!got || got->closed || got->bytes == 0U) {
                    break;
                }
                form.append(reinterpret_cast<const char*>(rx_buf.data()), got->bytes);
            }
        }
        const std::string submitted = PercentDecode(QueryParam(form, "pin"));
        if (!config_.require_pin || ConstantTimeStringEq(submitted, pin_)) {
            failed_pin_attempts_.store(0U, std::memory_order_release);
            const bool is_https =
                EqualsIgnoreCaseAscii(head->Header("x-forwarded-proto"), "https");
            const std::string extra = std::format(
                "Location: {}/\r\n"
                "Set-Cookie: pigeon_ws={}; Path={}; HttpOnly; SameSite=Strict{}\r\n",
                prefix, cookie_secret_, prefix, is_https ? "; Secure" : "");
            SendSimpleResponse(sock, "303 See Other", "text/plain", "", extra);
            return;
        }
        failed_pin_attempts_.fetch_add(1U, std::memory_order_acq_rel);
        SendSimpleResponse(sock, "401 Unauthorized", "text/html; charset=utf-8",
                           RenderPinPage(config_.device_name, token_, true));
        return;
    }

    if (!IsAuthorized(head->Header("cookie"))) {
        if (head->method == "GET" && (sub.empty() || sub == "/")) {
            SendSimpleResponse(sock, "200 OK", "text/html; charset=utf-8",
                               RenderPinPage(config_.device_name, token_, false));
        } else {
            SendSimpleResponse(sock, "401 Unauthorized", "text/plain", "Unauthorized");
        }
        return;
    }

    if (head->method == "GET" && (sub.empty() || sub == "/")) {
        if (config_.mode == WebShareMode::Send) {
            std::vector<WebShareFileView> views;
            views.reserve(config_.items.size());
            for (const auto& item : config_.items) {
                views.push_back(WebShareFileView{.name = item.relative_path, .size = item.size});
            }
            SendSimpleResponse(sock, "200 OK", "text/html; charset=utf-8",
                               RenderSendPage(config_.device_name, token_, views));
        } else {
            SendSimpleResponse(sock, "200 OK", "text/html; charset=utf-8",
                               RenderReceivePage(config_.device_name, token_));
        }
        return;
    }

    if (head->method == "GET" && config_.mode == WebShareMode::Send && sub.starts_with("/file/")) {
        const std::string_view idx_sv = sub.substr(6U);
        std::size_t idx = 0;
        auto [ptr, ec] = std::from_chars(idx_sv.data(), idx_sv.data() + idx_sv.size(), idx);
        if (ec != std::errc{} || ptr != idx_sv.data() + idx_sv.size() ||
            idx >= config_.items.size() || config_.items[idx].source == nullptr) {
            SendSimpleResponse(sock, "404 Not Found", "text/plain", "File not found");
            return;
        }
        const auto& item = config_.items[idx];
        const std::string leaf = std::filesystem::path(item.relative_path).filename().string();
        const std::string disp = FormatContentDisposition(leaf.empty() ? item.relative_path : leaf);
        const std::string_view mime = GuessMimeType(item.relative_path);

        std::uint64_t start = 0;
        std::uint64_t end = item.size > 0U ? item.size - 1U : 0U;
        bool is_partial = false;
        const std::string_view range_hdr = head->Header("range");
        if (!range_hdr.empty()) {
            const auto parsed_range = ParseHttpByteRange(range_hdr, item.size);
            if (!parsed_range.has_value()) {
                const std::string extra = std::format("Content-Range: bytes */{}\r\n", item.size);
                SendSimpleResponse(sock, "416 Range Not Satisfiable", "text/plain",
                                   "Invalid range", extra);
                return;
            }
            start = parsed_range->start;
            end = parsed_range->end;
            is_partial = true;
        }

        const std::uint64_t content_len = item.size == 0U ? 0U : (end - start + 1U);
        std::string hdr;
        if (is_partial) {
            hdr = std::format(
                "HTTP/1.1 206 Partial Content\r\n"
                "Content-Type: {}\r\n"
                "Content-Disposition: {}\r\n"
                "Accept-Ranges: bytes\r\n"
                "Content-Range: bytes {}-{}/{}\r\n"
                "Content-Length: {}\r\n"
                "Cache-Control: no-store\r\n"
                "X-Content-Type-Options: nosniff\r\n"
                "Referrer-Policy: no-referrer\r\n"
                "X-Robots-Tag: noindex, nofollow\r\n"
                "Connection: close\r\n\r\n",
                mime, disp, start, end, item.size, content_len);
        } else {
            hdr = std::format(
                "HTTP/1.1 200 OK\r\n"
                "Content-Type: {}\r\n"
                "Content-Disposition: {}\r\n"
                "Accept-Ranges: bytes\r\n"
                "Content-Length: {}\r\n"
                "Cache-Control: no-store\r\n"
                "X-Content-Type-Options: nosniff\r\n"
                "Referrer-Policy: no-referrer\r\n"
                "X-Robots-Tag: noindex, nofollow\r\n"
                "Connection: close\r\n\r\n",
                mime, disp, content_len);
        }
        if (!SendText(sock, hdr)) {
            return;
        }

        std::vector<std::byte> io_buf(kStreamChunkBytes);
        std::uint64_t pos = start;
        std::uint64_t remaining = content_len;
        while (remaining > 0U && running_.load(std::memory_order_acquire)) {
            const std::size_t take =
                remaining < io_buf.size() ? static_cast<std::size_t>(remaining) : io_buf.size();
            auto got = item.source->Read(pos, std::span<std::byte>(io_buf.data(), take));
            if (!got || *got == 0U) {
                return;
            }
            if (!SendAll(sock, std::span<const std::uint8_t>(
                                   reinterpret_cast<const std::uint8_t*>(io_buf.data()), *got))) {
                return;
            }
            pos += *got;
            remaining -= *got;
            bytes_transferred_.fetch_add(*got, std::memory_order_relaxed);
            TouchActivity();
            if (config_.send_limiter) {
                config_.send_limiter->Throttle(*got, stop_flag_);
            }
        }
        if (!is_partial || pos >= item.size) {
            files_served_.fetch_add(1U, std::memory_order_relaxed);
            NotifyChanged();
        }
        return;
    }

    if (head->method == "GET" && config_.mode == WebShareMode::Send &&
        sub == "/download-all.zip") {
        const std::string hdr =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: application/zip\r\n"
            "Content-Disposition: attachment; filename=\"pigeon-files.zip\"\r\n"
            "Transfer-Encoding: chunked\r\n"
            "Cache-Control: no-store\r\n"
            "X-Content-Type-Options: nosniff\r\n"
            "Referrer-Policy: no-referrer\r\n"
            "X-Robots-Tag: noindex, nofollow\r\n"
            "Connection: close\r\n\r\n";
        if (!SendText(sock, hdr)) {
            return;
        }

        std::vector<ZipEntryInput> zip_entries;
        zip_entries.reserve(config_.items.size());
        for (const auto& item : config_.items) {
            if (item.source != nullptr) {
                zip_entries.push_back(
                    ZipEntryInput{.archive_path = item.relative_path, .source = item.source.get()});
            }
        }

        std::vector<std::uint8_t> chunk_frame;
        auto write_chunk = [&](std::span<const std::uint8_t> chunk) -> Result<void> {
            if (!running_.load(std::memory_order_acquire) ||
                stop_flag_.load(std::memory_order_acquire)) {
                return MakeError(ErrorCode::Cancelled, "Server stopped");
            }
            if (chunk.empty()) {
                return {};
            }
            const std::string prefix_hex = std::format("{:x}\r\n", chunk.size());
            chunk_frame.clear();
            chunk_frame.reserve(prefix_hex.size() + chunk.size() + 2U);
            chunk_frame.insert(chunk_frame.end(),
                               reinterpret_cast<const std::uint8_t*>(prefix_hex.data()),
                               reinterpret_cast<const std::uint8_t*>(prefix_hex.data()) +
                                   prefix_hex.size());
            chunk_frame.insert(chunk_frame.end(), chunk.begin(), chunk.end());
            chunk_frame.push_back(static_cast<std::uint8_t>('\r'));
            chunk_frame.push_back(static_cast<std::uint8_t>('\n'));
            if (auto r = SendAll(sock, chunk_frame); !r) {
                return r;
            }
            bytes_transferred_.fetch_add(chunk.size(), std::memory_order_relaxed);
            TouchActivity();
            if (config_.send_limiter) {
                config_.send_limiter->Throttle(chunk.size(), stop_flag_);
            }
            return {};
        };

        if (StreamStoreZip(zip_entries, write_chunk, stop_flag_).has_value()) {
            (void)SendText(sock, "0\r\n\r\n");
            files_served_.fetch_add(zip_entries.size(), std::memory_order_relaxed);
            NotifyChanged();
        }
        return;
    }

    if (head->method == "POST" && config_.mode == WebShareMode::Receive && sub == "/upload") {
        if (!head->content_length.has_value()) {
            SendSimpleResponse(sock, "411 Length Required", "text/plain",
                               "Content-Length required");
            return;
        }
        if (config_.max_upload_bytes > 0U && *head->content_length > config_.max_upload_bytes) {
            SendSimpleResponse(sock, "413 Payload Too Large", "text/plain",
                               "Upload exceeds maximum allowed size");
            return;
        }
        std::string raw_name = PercentDecode(QueryParam(head->query, "name"));
        if (raw_name.empty()) {
            raw_name = "upload.bin";
        }
        const std::size_t slash = raw_name.find_last_of("/\\");
        if (slash != std::string::npos) {
            raw_name = raw_name.substr(slash + 1U);
        }
        auto clean_rel = SanitizeRelativePath(raw_name);
        if (!clean_rel) {
            SendSimpleResponse(sock, "400 Bad Request", "text/plain", "Invalid filename");
            return;
        }

        Result<std::unique_ptr<FileSink>> sink_res =
            MakeError(ErrorCode::IoError, "No upload sink configured");
        if (config_.custom_sink_factory) {
            sink_res = config_.custom_sink_factory(clean_rel->string());
        } else {
            std::error_code ec;
            std::filesystem::create_directories(config_.download_dir, ec);
            auto pfs = PathFileSink::Create(config_.download_dir, *clean_rel);
            if (pfs) {
                sink_res = std::unique_ptr<FileSink>(std::move(*pfs));
            } else {
                sink_res = std::unexpected(pfs.error());
            }
        }
        if (!sink_res) {
            SendSimpleResponse(sock, "500 Internal Server Error", "text/plain",
                               "Failed to open destination file");
            return;
        }
        auto sink = std::move(*sink_res);

        const std::uint64_t expected_len = *head->content_length;
        std::uint64_t received = 0;
        if (!trailing_body.empty()) {
            const std::size_t take =
                std::min<std::uint64_t>(trailing_body.size(), expected_len);
            if (!sink->Write(std::span<const std::byte>(
                    reinterpret_cast<const std::byte*>(trailing_body.data()), take))) {
                sink->Abort();
                SendSimpleResponse(sock, "500 Internal Server Error", "text/plain", "Write failed");
                return;
            }
            received += take;
            bytes_transferred_.fetch_add(take, std::memory_order_relaxed);
        }

        std::vector<std::byte> io_buf(kStreamChunkBytes);
        while (received < expected_len && running_.load(std::memory_order_acquire)) {
            const std::uint64_t rem = expected_len - received;
            const std::size_t want =
                rem < io_buf.size() ? static_cast<std::size_t>(rem) : io_buf.size();
            auto got = sock.Recv(std::span<std::byte>(io_buf.data(), want));
            if (!got || got->closed || got->bytes == 0U) {
                sink->Abort();
                return;
            }
            if (!sink->Write(std::span<const std::byte>(io_buf.data(), got->bytes))) {
                sink->Abort();
                SendSimpleResponse(sock, "500 Internal Server Error", "text/plain", "Write failed");
                return;
            }
            received += got->bytes;
            bytes_transferred_.fetch_add(got->bytes, std::memory_order_relaxed);
            TouchActivity();
            if (config_.receive_limiter) {
                config_.receive_limiter->Throttle(got->bytes, stop_flag_);
            }
        }

        if (received != expected_len || !sink->Commit()) {
            sink->Abort();
            SendSimpleResponse(sock, "500 Internal Server Error", "text/plain", "Commit failed");
            return;
        }

        files_received_.fetch_add(1U, std::memory_order_relaxed);
        NotifyChanged();
        SendSimpleResponse(sock, "200 OK", "application/json", "{\"ok\":true}");
        return;
    }

    SendSimpleResponse(sock, "404 Not Found", "text/plain", "Not found");
}

} // namespace pigeon
