#include "telemetry_server.hpp"

#include <ws2tcpip.h>
#include <wincrypt.h>
#include <algorithm>
#include <cstring>

namespace {
constexpr const char* kWsMagicGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
} // namespace

TelemetryServer::~TelemetryServer() {
    stop();
}

bool TelemetryServer::start(uint16_t port) {
    if (running_.load()) return true;

    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        return false;
    }

    listenSocket_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listenSocket_ == INVALID_SOCKET) {
        WSACleanup();
        return false;
    }

    int opt = 1;
    setsockopt(listenSocket_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = inet_addr("127.0.0.1");
    addr.sin_port = htons(port);

    if (bind(listenSocket_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR ||
        listen(listenSocket_, SOMAXCONN) == SOCKET_ERROR) {
        closesocket(listenSocket_);
        listenSocket_ = INVALID_SOCKET;
        WSACleanup();
        return false;
    }

    running_.store(true);
    serverThread_ = std::thread(&TelemetryServer::acceptLoop, this);
    return true;
}

void TelemetryServer::stop() {
    if (!running_.exchange(false)) {
        return;
    }

    if (listenSocket_ != INVALID_SOCKET) {
        closesocket(listenSocket_);
        listenSocket_ = INVALID_SOCKET;
    }

    {
        std::lock_guard<std::mutex> lock(clientsMutex_);
        for (SOCKET s : clients_) {
            closesocket(s);
        }
        clients_.clear();
        clientCount_.store(0);
    }

    if (serverThread_.joinable()) {
        serverThread_.join();
    }

    WSACleanup();
}

bool TelemetryServer::hasClients() const {
    return clientCount_.load() > 0;
}

void TelemetryServer::acceptLoop() {
    while (running_.load()) {
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(listenSocket_, &readSet);

        timeval tv{};
        tv.tv_sec = 0;
        tv.tv_usec = 200000; // 200 ms

        int sel = select(0, &readSet, nullptr, nullptr, &tv);
        if (sel <= 0) {
            continue;
        }

        SOCKET client = accept(listenSocket_, nullptr, nullptr);
        if (client == INVALID_SOCKET) {
            continue;
        }

        // Desactivar algoritmo de Nagle para baja latencia en coordenadas
        int nodelay = 1;
        setsockopt(client, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));

        if (!performHandshake(client)) {
            closesocket(client);
            continue;
        }

        std::lock_guard<std::mutex> lock(clientsMutex_);
        clients_.push_back(client);
        clientCount_.store(static_cast<int>(clients_.size()));
    }
}

bool TelemetryServer::performHandshake(SOCKET client) {
    DWORD timeoutMs = 1500;
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));

    char buf[2048]{};
    int received = recv(client, buf, sizeof(buf) - 1, 0);
    if (received <= 0) {
        return false;
    }

    std::string req(buf, received);
    const std::string keyHeader = "Sec-WebSocket-Key:";
    size_t pos = req.find(keyHeader);
    if (pos == std::string::npos) {
        // Búsqueda insensible a mayúsculas básica para sec-websocket-key:
        std::string lower = req;
        for (char& ch : lower) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        pos = lower.find("sec-websocket-key:");
        if (pos == std::string::npos) return false;
    }

    pos += keyHeader.size();
    while (pos < req.size() && (req[pos] == ' ' || req[pos] == '\t')) ++pos;
    size_t end = req.find_first_of("\r\n", pos);
    if (end == std::string::npos) return false;

    std::string clientKey = req.substr(pos, end - pos);
    std::string acceptKey = computeWebSocketAccept(clientKey);
    if (acceptKey.empty()) return false;

    std::string resp =
        "HTTP/1.1 101 Switching Protocols\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Accept: " + acceptKey + "\r\n\r\n";

    int sent = send(client, resp.data(), static_cast<int>(resp.size()), 0);
    return sent == static_cast<int>(resp.size());
}

std::string TelemetryServer::computeWebSocketAccept(const std::string& clientKey) {
    std::string combined = clientKey + kWsMagicGuid;

    HCRYPTPROV hProv = 0;
    HCRYPTHASH hHash = 0;
    if (!CryptAcquireContextA(&hProv, nullptr, nullptr, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT)) {
        return "";
    }

    std::string result;
    if (CryptCreateHash(hProv, CALG_SHA1, 0, 0, &hHash)) {
        if (CryptHashData(hHash, reinterpret_cast<const BYTE*>(combined.data()),
                          static_cast<DWORD>(combined.size()), 0)) {
            BYTE hash[20]{};
            DWORD hashLen = sizeof(hash);
            if (CryptGetHashParam(hHash, HP_HASHVAL, hash, &hashLen, 0)) {
                DWORD b64Len = 0;
                if (CryptBinaryToStringA(hash, hashLen, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
                                         nullptr, &b64Len)) {
                    result.resize(b64Len);
                    if (CryptBinaryToStringA(hash, hashLen, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
                                             result.data(), &b64Len)) {
                        // Quitar null-terminator si quedó incluido
                        if (!result.empty() && result.back() == '\0') {
                            result.pop_back();
                        }
                    } else {
                        result.clear();
                    }
                }
            }
        }
        CryptDestroyHash(hHash);
    }
    CryptReleaseContext(hProv, 0);
    return result;
}

bool TelemetryServer::sendFrame(SOCKET client, const std::string& text) {
    std::vector<uint8_t> frame;
    frame.reserve(text.size() + 10);
    frame.push_back(0x81); // FIN + Text frame

    size_t len = text.size();
    if (len <= 125) {
        frame.push_back(static_cast<uint8_t>(len));
    } else if (len <= 65535) {
        frame.push_back(126);
        frame.push_back(static_cast<uint8_t>((len >> 8) & 0xFF));
        frame.push_back(static_cast<uint8_t>(len & 0xFF));
    } else {
        return false;
    }

    frame.insert(frame.end(), text.begin(), text.end());
    int sent = send(client, reinterpret_cast<const char*>(frame.data()), static_cast<int>(frame.size()), 0);
    return sent == static_cast<int>(frame.size());
}

void TelemetryServer::broadcastText(const std::string& message) {
    if (!hasClients()) return;

    std::lock_guard<std::mutex> lock(clientsMutex_);
    for (auto it = clients_.begin(); it != clients_.end();) {
        if (!sendFrame(*it, message)) {
            closesocket(*it);
            it = clients_.erase(it);
        } else {
            ++it;
        }
    }
    clientCount_.store(static_cast<int>(clients_.size()));
}
