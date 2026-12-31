#pragma once

#include <winsock2.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class TelemetryServer {
public:
    TelemetryServer() = default;
    ~TelemetryServer();

    bool start(uint16_t port = 8765);
    void stop();

    bool hasClients() const;
    void broadcastText(const std::string& message);

private:
    std::atomic<bool> running_{false};
    SOCKET listenSocket_ = INVALID_SOCKET;
    std::thread serverThread_;

    mutable std::mutex clientsMutex_;
    std::vector<SOCKET> clients_;
    std::atomic<int> clientCount_{0};

    void acceptLoop();
    bool performHandshake(SOCKET client);
    static std::string computeWebSocketAccept(const std::string& clientKey);
    static bool sendFrame(SOCKET client, const std::string& text);
};
