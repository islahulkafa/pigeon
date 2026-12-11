#include "web/cloudflare_tunnel.hpp"

#include "platform/file.hpp"

#include <array>
#include <chrono>
#include <format>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#endif

namespace pigeon {

namespace {

[[nodiscard]] bool IsValidSubdomainChar(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
}

#ifdef _WIN32
struct WinHttpHandle {
    HINTERNET h{nullptr};
    WinHttpHandle() = default;
    explicit WinHttpHandle(HINTERNET handle) noexcept : h(handle) {}
    ~WinHttpHandle() noexcept {
        if (h != nullptr) {
            WinHttpCloseHandle(h);
        }
    }
    WinHttpHandle(const WinHttpHandle&) = delete;
    WinHttpHandle& operator=(const WinHttpHandle&) = delete;
};

struct Win32Handle {
    HANDLE h{nullptr};
    Win32Handle() = default;
    explicit Win32Handle(HANDLE handle) noexcept : h(handle) {}
    ~Win32Handle() noexcept {
        if (h != nullptr && h != INVALID_HANDLE_VALUE) {
            CloseHandle(h);
        }
    }
    Win32Handle(const Win32Handle&) = delete;
    Win32Handle& operator=(const Win32Handle&) = delete;
    void Reset(HANDLE next = nullptr) noexcept {
        if (h != nullptr && h != INVALID_HANDLE_VALUE) {
            CloseHandle(h);
        }
        h = next;
    }
    [[nodiscard]] HANDLE Release() noexcept {
        HANDLE tmp = h;
        h = nullptr;
        return tmp;
    }
};
#endif

} // namespace

std::optional<std::string> ExtractTryCloudflareUrl(std::string_view line) {
    constexpr std::string_view kScheme = "https://";
    constexpr std::string_view kSuffix = ".trycloudflare.com";

    std::size_t search_from = 0;
    while (search_from < line.size()) {
        const std::size_t start = line.find(kScheme, search_from);
        if (start == std::string_view::npos) {
            return std::nullopt;
        }
        const std::size_t host_start = start + kScheme.size();
        std::size_t end = host_start;
        while (end < line.size()) {
            const char c = line[end];
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.') {
                ++end;
            } else {
                break;
            }
        }
        const std::string_view host = line.substr(host_start, end - host_start);
        // Reject if followed directly by path/query/port/uppercase/etc.
        if (end < line.size()) {
            const char after = line[end];
            if (after == '/' || after == '?' || after == ':' || after == '#' || after == '@' ||
                (after >= 'A' && after <= 'Z') || after == '_') {
                search_from = host_start;
                continue;
            }
        }
        if (host.size() > kSuffix.size() && host.ends_with(kSuffix)) {
            const std::string_view sub = host.substr(0U, host.size() - kSuffix.size());
            if (!sub.empty() && sub.front() != '-' && sub.back() != '-' &&
                sub.find('.') == std::string_view::npos) {
                bool all_valid = true;
                for (char c : sub) {
                    if (!IsValidSubdomainChar(c)) {
                        all_valid = false;
                        break;
                    }
                }
                if (all_valid) {
                    return std::string(line.substr(start, end - start));
                }
            }
        }
        search_from = host_start;
    }
    return std::nullopt;
}

CloudflareTunnel::~CloudflareTunnel() noexcept { Stop(); }

std::filesystem::path CloudflareTunnel::ManagedBinaryPath(const std::filesystem::path& data_dir) {
#ifdef _WIN32
    return data_dir / "tools" / "cloudflared.exe";
#else
    return data_dir / "tools" / "cloudflared";
#endif
}

std::optional<std::filesystem::path>
CloudflareTunnel::FindBinary(const std::filesystem::path& data_dir) {
#ifdef _WIN32
    wchar_t found[MAX_PATH]{};
    const DWORD len = SearchPathW(nullptr, L"cloudflared.exe", nullptr, MAX_PATH, found, nullptr);
    if (len > 0U && len < MAX_PATH) {
        return std::filesystem::path(found);
    }
    const auto managed = ManagedBinaryPath(data_dir);
    std::error_code ec;
    if (std::filesystem::exists(managed, ec) && std::filesystem::is_regular_file(managed, ec)) {
        return managed;
    }
    return std::nullopt;
#else
    (void)data_dir;
    return std::nullopt;
#endif
}

void CloudflareTunnel::SetStatus(TunnelState state, std::string public_origin,
                                 std::string error_message, std::uint64_t dl_bytes,
                                 std::uint64_t dl_total) {
    {
        std::scoped_lock lock(mu_);
        status_.state = state;
        status_.public_origin = std::move(public_origin);
        status_.error_message = std::move(error_message);
        status_.download_bytes = dl_bytes;
        status_.download_total_bytes = dl_total;
    }
    NotifyChanged();
}

void CloudflareTunnel::NotifyChanged() noexcept {
    std::function<void()> cb;
    {
        std::scoped_lock lock(mu_);
        cb = on_changed_;
    }
    if (cb) {
        cb();
    }
}

TunnelStatus CloudflareTunnel::Status() const {
    std::scoped_lock lock(mu_);
    return status_;
}

void CloudflareTunnel::Stop() noexcept {
    stop_requested_.store(true, std::memory_order_release);
#ifdef _WIN32
    {
        std::scoped_lock lock(handle_mu_);
        if (read_pipe_ != nullptr) {
            CloseHandle(static_cast<HANDLE>(read_pipe_));
            read_pipe_ = nullptr;
        }
        if (job_handle_ != nullptr) {
            CloseHandle(static_cast<HANDLE>(job_handle_));
            job_handle_ = nullptr;
        }
    }
#endif
    if (worker_.joinable()) {
        worker_.request_stop();
        worker_.join();
    }
    SetStatus(TunnelState::Stopped);
}

void CloudflareTunnel::Start(std::uint16_t local_port, const std::filesystem::path& data_dir,
                             std::function<void()> on_changed) {
    Stop();
    {
        std::scoped_lock lock(mu_);
        on_changed_ = std::move(on_changed);
    }
    stop_requested_.store(false, std::memory_order_release);

#ifdef _WIN32
    auto bin = FindBinary(data_dir);
    if (!bin.has_value()) {
        SetStatus(TunnelState::MissingBinary);
        return;
    }

    SetStatus(TunnelState::Starting);
    worker_ = std::jthread([this, local_port, bin_path = *bin](std::stop_token) {
        RunTunnelProcess(local_port, bin_path);
    });
#else
    (void)local_port;
    (void)data_dir;
    SetStatus(TunnelState::Error, {}, "Online tunnel is only supported on Windows");
#endif
}

void CloudflareTunnel::RunTunnelProcess(std::uint16_t local_port,
                                        const std::filesystem::path& bin_path) {
#ifdef _WIN32
    SetStatus(TunnelState::Starting);
    Win32Handle job(CreateJobObjectW(nullptr, nullptr));
    if (job.h == nullptr) {
        SetStatus(TunnelState::Error, {}, "Failed to create Win32 job object");
        return;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
    jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (SetInformationJobObject(job.h, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli)) ==
        FALSE) {
        SetStatus(TunnelState::Error, {}, "Failed to configure job object");
        return;
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE raw_read = nullptr;
    HANDLE raw_write = nullptr;
    if (CreatePipe(&raw_read, &raw_write, &sa, 0) == FALSE) {
        SetStatus(TunnelState::Error, {}, "Failed to create pipe for cloudflared");
        return;
    }
    Win32Handle read_pipe(raw_read);
    Win32Handle write_pipe(raw_write);
    SetHandleInformation(read_pipe.h, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = write_pipe.h;
    si.hStdError = write_pipe.h;
    si.hStdInput = nullptr;

    std::wstring cmd = std::format(L"\"{}\" tunnel --no-autoupdate --url http://127.0.0.1:{}",
                                   bin_path.wstring(), local_port);

    PROCESS_INFORMATION pi{};
    const BOOL created = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                        CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr, &si,
                                        &pi);
    write_pipe.Reset();
    if (created == FALSE) {
        SetStatus(TunnelState::Error, {}, "Failed to launch cloudflared.exe");
        return;
    }
    Win32Handle proc(pi.hProcess);
    Win32Handle thread(pi.hThread);

    if (AssignProcessToJobObject(job.h, proc.h) == FALSE) {
        TerminateProcess(proc.h, 1U);
        SetStatus(TunnelState::Error, {}, "Failed to assign cloudflared to job object");
        return;
    }
    ResumeThread(thread.h);
    thread.Reset();

    {
        std::scoped_lock lock(handle_mu_);
        if (stop_requested_.load(std::memory_order_acquire)) {
            return;
        }
        job_handle_ = job.Release();
        read_pipe_ = read_pipe.Release();
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(25);
    std::string line_buf;
    std::array<char, 1024> chunk{};
    bool ready = false;

    while (!stop_requested_.load(std::memory_order_acquire)) {
        HANDLE rp = nullptr;
        {
            std::scoped_lock lock(handle_mu_);
            rp = static_cast<HANDLE>(read_pipe_);
        }
        if (rp == nullptr) {
            break;
        }
        if (!ready && std::chrono::steady_clock::now() > deadline) {
            SetStatus(TunnelState::Error, {}, "Timed out waiting for Cloudflare tunnel URL");
            break;
        }
        DWORD avail = 0;
        if (PeekNamedPipe(rp, nullptr, 0, nullptr, &avail, nullptr) == FALSE) {
            break;
        }
        if (avail == 0U) {
            DWORD exit_code = STILL_ACTIVE;
            if (GetExitCodeProcess(proc.h, &exit_code) != FALSE && exit_code != STILL_ACTIVE) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }
        DWORD got = 0;
        if (ReadFile(rp, chunk.data(), static_cast<DWORD>(chunk.size()), &got, nullptr) == FALSE ||
            got == 0U) {
            break;
        }
        if (!ready) {
            line_buf.append(chunk.data(), got);
            std::size_t nl = 0;
            while ((nl = line_buf.find('\n')) != std::string::npos) {
                const std::string_view line(line_buf.data(), nl);
                if (auto url = ExtractTryCloudflareUrl(line); url.has_value()) {
                    ready = true;
                    SetStatus(TunnelState::Ready, std::move(*url));
                    break;
                }
                line_buf.erase(0U, nl + 1U);
            }
            if (!ready && line_buf.size() > 8192U) {
                line_buf.erase(0U, line_buf.size() - 2048U);
            }
        }
    }

    if (!ready && !stop_requested_.load(std::memory_order_acquire)) {
        const auto cur = Status();
        if (cur.state != TunnelState::Error) {
            SetStatus(TunnelState::Error, {}, "cloudflared exited before opening tunnel");
        }
    }
#else
    (void)local_port;
    (void)bin_path;
#endif
}

void CloudflareTunnel::DownloadBinaryAndStart(std::uint16_t local_port,
                                              const std::filesystem::path& data_dir,
                                              std::function<void()> on_changed) {
    Stop();
    {
        std::scoped_lock lock(mu_);
        on_changed_ = std::move(on_changed);
    }
    stop_requested_.store(false, std::memory_order_release);

#ifdef _WIN32
    SetStatus(TunnelState::Downloading, {}, {}, 0U, 0U);
    worker_ = std::jthread([this, local_port, data_dir](std::stop_token) {
        const auto bin_path = ManagedBinaryPath(data_dir);
        auto tmp_path = bin_path;
        tmp_path += ".tmp";
        std::error_code ec;
        std::filesystem::create_directories(bin_path.parent_path(), ec);
        std::filesystem::remove(tmp_path, ec);

        WinHttpHandle session(WinHttpOpen(L"Pigeon/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                          WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
        if (session.h == nullptr) {
            SetStatus(TunnelState::Error, {}, "Failed to initialize WinHTTP");
            return;
        }
        WinHttpHandle conn(WinHttpConnect(session.h, L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0));
        if (conn.h == nullptr) {
            SetStatus(TunnelState::Error, {}, "Failed to connect to GitHub");
            return;
        }
        WinHttpHandle req(WinHttpOpenRequest(
            conn.h, L"GET",
            L"/cloudflare/cloudflared/releases/latest/download/cloudflared-windows-amd64.exe",
            nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
        if (req.h == nullptr) {
            SetStatus(TunnelState::Error, {}, "Failed to create HTTPS request");
            return;
        }
        if (WinHttpSendRequest(req.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0,
                               0, 0) == FALSE ||
            WinHttpReceiveResponse(req.h, nullptr) == FALSE) {
            SetStatus(TunnelState::Error, {}, "Failed to download cloudflared from GitHub");
            return;
        }

        DWORD status_code = 0;
        DWORD sc_len = sizeof(status_code);
        WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &sc_len,
                            WINHTTP_NO_HEADER_INDEX);
        if (status_code != 200U) {
            SetStatus(TunnelState::Error, {},
                      std::format("Download failed with HTTP {}", status_code));
            return;
        }

        wchar_t cl_buf[32]{};
        DWORD cl_len = sizeof(cl_buf);
        std::uint64_t total_bytes = 0;
        if (WinHttpQueryHeaders(req.h, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX,
                                cl_buf, &cl_len, WINHTTP_NO_HEADER_INDEX) != FALSE) {
            total_bytes = _wcstoui64(cl_buf, nullptr, 10);
        }

        bool download_ok = false;
        {
            auto out_file = NativeFile::CreateTruncated(tmp_path, true);
            if (!out_file) {
                SetStatus(TunnelState::Error, {}, "Failed to create cloudflared.exe.tmp");
                return;
            }
            std::vector<std::uint8_t> buf(65536U);
            std::uint64_t written_total = 0;
            bool checked_mz = false;
            auto last_notify = std::chrono::steady_clock::now();

            while (!stop_requested_.load(std::memory_order_acquire)) {
                DWORD avail = 0;
                if (WinHttpQueryDataAvailable(req.h, &avail) == FALSE) {
                    break;
                }
                if (avail == 0U) {
                    download_ok = written_total > 0U && checked_mz;
                    break;
                }
                const DWORD to_read =
                    avail < buf.size() ? avail : static_cast<DWORD>(buf.size());
                DWORD got = 0;
                if (WinHttpReadData(req.h, buf.data(), to_read, &got) == FALSE || got == 0U) {
                    break;
                }
                if (!checked_mz) {
                    if (got < 2U || buf[0] != 'M' || buf[1] != 'Z') {
                        SetStatus(TunnelState::Error, {}, "Downloaded file is not a valid Windows executable");
                        break;
                    }
                    checked_mz = true;
                }
                auto w = out_file->WriteAt(
                    written_total,
                    std::span<const std::byte>(reinterpret_cast<const std::byte*>(buf.data()), got));
                if (!w) {
                    SetStatus(TunnelState::Error, {}, "Disk write error saving cloudflared");
                    break;
                }
                written_total += got;
                const auto now = std::chrono::steady_clock::now();
                if ((now - last_notify) >= std::chrono::milliseconds(100)) {
                    last_notify = now;
                    SetStatus(TunnelState::Downloading, {}, {}, written_total, total_bytes);
                }
            }
            if (download_ok) {
                download_ok = out_file->Flush().has_value();
            }
        }

        if (!download_ok || stop_requested_.load(std::memory_order_acquire)) {
            std::filesystem::remove(tmp_path, ec);
            if (!stop_requested_.load(std::memory_order_acquire)) {
                const auto cur = Status();
                if (cur.state != TunnelState::Error) {
                    SetStatus(TunnelState::Error, {}, "cloudflared download failed");
                }
            }
            return;
        }

        std::filesystem::rename(tmp_path, bin_path, ec);
        if (ec) {
            std::filesystem::remove(tmp_path, ec);
            SetStatus(TunnelState::Error, {},
                      std::format("Failed to install cloudflared: {}", ec.message()));
            return;
        }

        RunTunnelProcess(local_port, bin_path);
    });
#else
    (void)local_port;
    (void)data_dir;
    SetStatus(TunnelState::Error, {}, "Online tunnel is only supported on Windows");
#endif
}

} // namespace pigeon
