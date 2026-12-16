#include "updater.h"

#include <windows.h>
#include <winhttp.h>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

#pragma comment(lib, "winhttp.lib")

namespace vb {

namespace {

std::mutex        g_mtx;
UpdateStatus      g_status;
std::string       g_downloadUrl;
std::atomic<bool> g_cancel{false};
std::atomic<bool> g_busy{false};
std::thread       g_worker;

static bool parseSemver(const std::string& raw, int& maj, int& min, int& pat) {
    const char* p = raw.c_str();
    if (*p == 'v' || *p == 'V') ++p;
    maj = min = pat = 0;
    return std::sscanf(p, "%d.%d.%d", &maj, &min, &pat) >= 2;
}

static bool isNewerVersion(const std::string& remote, const std::string& local) {
    int rMaj = 0, rMin = 0, rPat = 0;
    int lMaj = 0, lMin = 0, lPat = 0;
    if (!parseSemver(remote, rMaj, rMin, rPat) || !parseSemver(local, lMaj, lMin, lPat)) return false;
    if (rMaj != lMaj) return rMaj > lMaj;
    if (rMin != lMin) return rMin > lMin;
    return rPat > lPat;
}

static std::string findJsonField(const std::string& json, const std::string& key, size_t startPos = 0) {
    std::string needle = "\"" + key + "\"";
    auto pos = json.find(needle, startPos);
    if (pos == std::string::npos) return {};
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return {};
    pos = json.find('\"', pos + 1);
    if (pos == std::string::npos) return {};
    std::string out;
    for (size_t i = pos + 1; i < json.size(); ++i) {
        if (json[i] == '\\' && i + 1 < json.size()) {
            out += json[++i];
        } else if (json[i] == '\"') {
            break;
        } else {
            out += json[i];
        }
    }
    return out;
}

static std::string findAssetDownloadUrl(const std::string& json, const std::string& assetName) {
    size_t searchPos = 0;
    while (true) {
        std::string url = findJsonField(json, "browser_download_url", searchPos);
        if (url.empty()) return {};
        if (url.size() >= assetName.size() &&
            url.compare(url.size() - assetName.size(), assetName.size(), assetName) == 0) {
            return url;
        }
        auto next = json.find("browser_download_url", searchPos);
        if (next == std::string::npos) return {};
        searchPos = next + 20;
    }
}

static bool httpGet(const std::wstring& fullUrl, std::vector<char>& outBytes,
                    bool trackProgress, std::string& outErr) {
    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {};
    wchar_t path[1024] = {};
    uc.lpszHostName     = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath      = path;
    uc.dwUrlPathLength  = 1024;

    if (!WinHttpCrackUrl(fullUrl.c_str(), static_cast<DWORD>(fullUrl.size()), 0, &uc)) {
        outErr = "Invalid URL";
        return false;
    }

    HINTERNET hSession = WinHttpOpen(L"ViceBenchmark/1.1.0",
                                     WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        outErr = "WinHttpOpen failed";
        return false;
    }

    WinHttpSetTimeouts(hSession, 5000, 6000, 6000, 15000);
    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hSession, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        outErr = "Connection failed";
        return false;
    }

    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", path, nullptr,
                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        outErr = "OpenRequest failed";
        return false;
    }

    WinHttpAddRequestHeaders(hReq, L"Accept: application/vnd.github+json\r\n", static_cast<DWORD>(-1),
                             WINHTTP_ADDREQ_FLAG_ADD);

    bool ok = false;
    if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hReq, nullptr)) {

        DWORD statusCode = 0, sz = sizeof(statusCode);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &sz, WINHTTP_NO_HEADER_INDEX);

        DWORD contentLen = 0, clSz = sizeof(contentLen);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &contentLen, &clSz, WINHTTP_NO_HEADER_INDEX);

        if (statusCode == 200) {
            outBytes.clear();
            if (contentLen > 0 && contentLen < 32 * 1024 * 1024) {
                outBytes.reserve(contentLen);
            }
            char chunk[16384];
            DWORD read = 0;
            while (!g_cancel.load(std::memory_order_relaxed)) {
                DWORD avail = 0;
                if (!WinHttpQueryDataAvailable(hReq, &avail) || avail == 0) break;
                DWORD toRead = (avail < sizeof(chunk)) ? avail : sizeof(chunk);
                if (!WinHttpReadData(hReq, chunk, toRead, &read) || read == 0) break;
                outBytes.insert(outBytes.end(), chunk, chunk + read);
                if (trackProgress && contentLen > 0) {
                    int pct = static_cast<int>((outBytes.size() * 100ull) / contentLen);
                    if (pct > 100) pct = 100;
                    std::lock_guard<std::mutex> lk(g_mtx);
                    g_status.progressPct = pct;
                }
            }
            ok = !g_cancel.load(std::memory_order_relaxed) && !outBytes.empty();
        } else {
            outErr = "HTTP " + std::to_string(statusCode);
        }
    } else {
        outErr = "Network error";
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

static std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

static void joinPreviousWorker() {
    if (g_worker.joinable()) g_worker.join();
}

} // namespace

void updaterCheckAsync(bool userInitiated) {
    if (g_busy.exchange(true)) return;
    joinPreviousWorker();
    g_cancel.store(false, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        g_status.state = UpdateState::Checking;
        g_status.errorMsg.clear();
    }

    g_worker = std::thread([userInitiated]() {
        std::vector<char> body;
        std::string err;
        bool ok = httpGet(L"https://api.github.com/repos/pet3yy/ViceBenchmark/releases/latest",
                          body, false, err);
        std::lock_guard<std::mutex> lk(g_mtx);
        if (!ok) {
            g_status.state    = userInitiated ? UpdateState::Failed : UpdateState::Idle;
            g_status.errorMsg = err;
        } else {
            std::string json(body.begin(), body.end());
            std::string tag = findJsonField(json, "tag_name");
            std::string url = findAssetDownloadUrl(json, "ViceBenchmark.asi");
            if (tag.empty()) {
                g_status.state    = userInitiated ? UpdateState::Failed : UpdateState::Idle;
                g_status.errorMsg = "Invalid release response";
            } else if (isNewerVersion(tag, kCurrentVersion) && !url.empty()) {
                g_status.state         = UpdateState::Available;
                g_status.latestVersion = tag;
                g_downloadUrl          = url;
            } else {
                g_status.state         = UpdateState::UpToDate;
                g_status.latestVersion = tag;
            }
        }
        g_busy.store(false, std::memory_order_release);
    });
}

void updaterDownloadAsync(const std::string& asiPath) {
    std::string url;
    {
        std::lock_guard<std::mutex> lk(g_mtx);
        url = g_downloadUrl;
    }
    if (url.empty()) return;
    if (g_busy.exchange(true)) return;
    joinPreviousWorker();
    g_cancel.store(false, std::memory_order_relaxed);

    {
        std::lock_guard<std::mutex> lk(g_mtx);
        g_status.state       = UpdateState::Downloading;
        g_status.progressPct = 0;
        g_status.errorMsg.clear();
    }

    g_worker = std::thread([url, asiPath]() {
        std::vector<char> bytes;
        std::string err;
        bool ok = httpGet(utf8ToWide(url), bytes, true, err);
        if (ok) {
            // Verify valid Windows PE header ("MZ") and reasonable size (>32 KB)
            if (bytes.size() < 32768 || bytes[0] != 'M' || bytes[1] != 'Z') {
                ok  = false;
                err = "Downloaded file is not a valid ASI binary";
            }
        }
        if (ok) {
            std::string tmpPath = asiPath + ".tmp";
            {
                std::ofstream f(tmpPath, std::ios::binary | std::ios::trunc);
                if (!f) {
                    ok  = false;
                    err = "Could not write temp file";
                } else {
                    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
                    ok = f.good();
                    if (!ok) err = "Disk write failed";
                }
            }
            if (ok) {
                if (!MoveFileExA(tmpPath.c_str(), asiPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                    DeleteFileA(tmpPath.c_str());
                    ok  = false;
                    err = "Could not replace ViceBenchmark.asi";
                }
            }
        }

        std::lock_guard<std::mutex> lk(g_mtx);
        if (ok) {
            g_status.state       = UpdateState::ReadyToReload;
            g_status.progressPct = 100;
        } else {
            g_status.state    = UpdateState::Failed;
            g_status.errorMsg = err;
        }
        g_busy.store(false, std::memory_order_release);
    });
}

UpdateStatus updaterGetStatus() {
    std::lock_guard<std::mutex> lk(g_mtx);
    return g_status;
}

void updaterShutdown() {
    g_cancel.store(true, std::memory_order_relaxed);
    joinPreviousWorker();
}

} // namespace vb
