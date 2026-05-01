#include "NetworkCore.h"

#include <ixwebsocket/IXNetSystem.h>
#include <ixwebsocket/IXWebSocket.h>
#include <ixwebsocket/IXWebSocketMessage.h>
#include <ixwebsocket/IXWebSocketMessageType.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

/*
做什么：
1. 对 NetworkCore 模块做端到端集成自测，而不是只做接口级“能调用”验证。
2. 重点覆盖真实 WebSocket 服务端的核心能力：连接建立、消息收发、广播、定向发送、主动断开、历史记录、错误回调。

怎么做：
1. 在同一个进程里启动 WebSocketServerModule，并放到独立线程运行，模拟真实服务端生命周期。
2. 使用两个真实 IXWebSocket 客户端连接本地环回地址，而不是手写假对象或桩对象。
3. 通过条件变量等待异步事件到达，再对共享状态做断言，避免只靠 sleep 判断结果。
4. 每完成一个测试阶段，就立即校验该阶段结果；一旦失败，立刻停掉客户端与服务端，避免后续阶段污染现场。

为什么：
1. 这个模块的风险点不在“函数是否存在”，而在“多线程回调、真实网络连接、消息投递、状态维护是否一致”。
2. 如果只做假对象测试，很容易漏掉 run/stop 生命周期、回调线程、连接状态更新、断开历史记录等真实交互问题。
3. 后续若有人扩展该模块，此文件也应作为“最小能力验收清单”，因此需要把思路和验证依据写清楚。
*/

namespace {

using networkcore::WebSocketServerModule;

struct ServerMessageEvent {
    int clientId = 0;
    std::vector<uint8_t> data;
    bool isBinary = false;
};

struct DisconnectEvent {
    int clientId = 0;
    std::string reason;
};

struct ClientEventState {
    bool opened = false;
    bool closed = false;
    std::vector<std::string> textMessages;
    std::vector<std::vector<uint8_t>> binaryMessages;
    std::vector<std::string> errors;
};

struct SharedState {
    std::mutex mutex;
    std::condition_variable cv;
    std::vector<int> connectedClientIds;
    std::vector<std::string> connectedAddresses;
    std::vector<ServerMessageEvent> serverMessages;
    std::vector<DisconnectEvent> disconnects;
    std::vector<std::string> serverErrors;
    ClientEventState clientA;
    ClientEventState clientB;
};

void notifyState(SharedState& state)
{
    state.cv.notify_all();
}

template <typename Predicate>
bool waitUntil(SharedState& state,
               Predicate predicate,
               std::chrono::milliseconds timeout)
{
    std::unique_lock<std::mutex> lock(state.mutex);
    return state.cv.wait_for(lock, timeout, [&]() { return predicate(); });
}

bool fail(const std::string& message)
{
    std::cout << "[FAIL] " << message << "\n";
    return false;
}

std::string bytesToString(const std::vector<uint8_t>& data)
{
    return std::string(data.begin(), data.end());
}

std::string bytesToBinaryPayload(const std::vector<uint8_t>& data)
{
    return std::string(reinterpret_cast<const char*>(data.data()), data.size());
}

void attachClientCallbacks(ix::WebSocket& client,
                           ClientEventState& clientState,
                           SharedState& sharedState,
                           const std::string& clientName)
{
    client.setOnMessageCallback(
        [&clientState, &sharedState, clientName](const ix::WebSocketMessagePtr& msg) {
            {
                std::lock_guard<std::mutex> lock(sharedState.mutex);
                switch (msg->type) {
                case ix::WebSocketMessageType::Open:
                    clientState.opened = true;
                    break;
                case ix::WebSocketMessageType::Close:
                    clientState.closed = true;
                    break;
                case ix::WebSocketMessageType::Error:
                    clientState.errors.push_back(msg->errorInfo.reason);
                    break;
                case ix::WebSocketMessageType::Message:
                    if (msg->binary) {
                        clientState.binaryMessages.emplace_back(
                            reinterpret_cast<const uint8_t*>(msg->str.data()),
                            reinterpret_cast<const uint8_t*>(msg->str.data()) + msg->str.size());
                    } else {
                        clientState.textMessages.push_back(msg->str);
                    }
                    break;
                default:
                    break;
                }
            }

            notifyState(sharedState);

            if (msg->type == ix::WebSocketMessageType::Error) {
                std::cout << "[INFO] " << clientName
                          << " error: " << msg->errorInfo.reason << "\n";
            }
        });
}

bool containsText(const std::vector<std::string>& messages, const std::string& expected)
{
    return std::find(messages.begin(), messages.end(), expected) != messages.end();
}

bool containsBinary(const std::vector<std::vector<uint8_t>>& messages,
                    const std::vector<uint8_t>& expected)
{
    return std::find(messages.begin(), messages.end(), expected) != messages.end();
}

int makeTestPort()
{
    const auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
    return 18080 + static_cast<int>(ticks % 1000);
}

bool runIntegrationTest()
{
    SharedState state;
    const int port = makeTestPort();
    std::atomic<bool> runReturned{false};
    std::atomic<bool> runResult{false};

    WebSocketServerModule server(
        port,
        [&state](int clientId, const std::vector<uint8_t>& data, bool isBinary) {
            {
                std::lock_guard<std::mutex> lock(state.mutex);
                ServerMessageEvent event;
                event.clientId = clientId;
                event.data = data;
                event.isBinary = isBinary;
                state.serverMessages.push_back(std::move(event));
            }
            notifyState(state);
        },
        [&state](int clientId, const std::string& remoteAddr) {
            {
                std::lock_guard<std::mutex> lock(state.mutex);
                state.connectedClientIds.push_back(clientId);
                state.connectedAddresses.push_back(remoteAddr);
            }
            notifyState(state);
        },
        [&state](int clientId, const std::string& reason) {
            {
                std::lock_guard<std::mutex> lock(state.mutex);
                DisconnectEvent event;
                event.clientId = clientId;
                event.reason = reason;
                state.disconnects.push_back(std::move(event));
            }
            notifyState(state);
        },
        [&state](int clientId, const std::string& errorMsg) {
            {
                std::lock_guard<std::mutex> lock(state.mutex);
                std::ostringstream oss;
                oss << "clientId=" << clientId << ", error=" << errorMsg;
                state.serverErrors.push_back(oss.str());
            }
            notifyState(state);
        });

    std::thread serverThread([&server, &runReturned, &runResult]() {
        runResult = server.run();
        runReturned = true;
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(200));

    ix::WebSocket clientA;
    ix::WebSocket clientB;
    const std::string url = "ws://127.0.0.1:" + std::to_string(port);
    clientA.setUrl(url);
    clientB.setUrl(url);
    attachClientCallbacks(clientA, state.clientA, state, "clientA");
    attachClientCallbacks(clientB, state.clientB, state, "clientB");

    clientA.start();
    clientB.start();

    if (!waitUntil(state,
                   [&]() {
                       return state.connectedClientIds.size() >= 2 &&
                              state.clientA.opened &&
                              state.clientB.opened;
                   },
                   std::chrono::seconds(5))) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("Two clients did not connect within the expected time.");
    }

    if (server.getOnlineCount() != 2) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("Server online client count is not 2.");
    }

    const std::string textFromClient = "hello-from-clientA";
    auto sendTextResult = clientA.send(textFromClient);
    if (!sendTextResult.success) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("clientA text send failed.");
    }

    if (!waitUntil(state,
                   [&]() {
                       return std::any_of(
                           state.serverMessages.begin(),
                           state.serverMessages.end(),
                           [&](const ServerMessageEvent& event) {
                               return !event.isBinary &&
                                      bytesToString(event.data) == textFromClient;
                           });
                   },
                   std::chrono::seconds(5))) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("Server did not receive text message from clientA.");
    }

    const std::vector<uint8_t> binaryFromClient{1, 2, 3, 4, 5};
    auto sendBinaryResult = clientB.sendBinary(bytesToBinaryPayload(binaryFromClient));
    if (!sendBinaryResult.success) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("clientB binary send failed.");
    }

    if (!waitUntil(state,
                   [&]() {
                       return std::any_of(
                           state.serverMessages.begin(),
                           state.serverMessages.end(),
                           [&](const ServerMessageEvent& event) {
                               return event.isBinary && event.data == binaryFromClient;
                           });
                   },
                   std::chrono::seconds(5))) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("Server did not receive binary message from clientB.");
    }

    const std::string broadcastText = "broadcast-text";
    if (server.sendText(0, broadcastText) != 2) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("Server broadcast text return value is not 2.");
    }

    if (!waitUntil(state,
                   [&]() {
                       return containsText(state.clientA.textMessages, broadcastText) &&
                              containsText(state.clientB.textMessages, broadcastText);
                   },
                   std::chrono::seconds(5))) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("Broadcast text was not received by both clients.");
    }

    const auto onlineClients = server.getOnlineClients();
    if (onlineClients.size() != 2) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("Server online client id list size is not 2.");
    }

    const int targetClientId = onlineClients.front();
    const std::string targetedText = "target-only-text";
    if (server.sendText(targetClientId, targetedText) != 1) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("Server targeted text send return value is not 1.");
    }

    if (!waitUntil(state,
                   [&]() {
                       const bool aGot = containsText(state.clientA.textMessages, targetedText);
                       const bool bGot = containsText(state.clientB.textMessages, targetedText);
                       return aGot != bGot;
                   },
                   std::chrono::seconds(5))) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("Targeted text was not received by exactly one client.");
    }

    const std::vector<uint8_t> targetedBinary{9, 8, 7, 6};
    if (server.sendBinary(targetClientId, targetedBinary) != 1) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("Server targeted binary send return value is not 1.");
    }

    if (!waitUntil(state,
                   [&]() {
                       const bool aGot = containsBinary(state.clientA.binaryMessages, targetedBinary);
                       const bool bGot = containsBinary(state.clientB.binaryMessages, targetedBinary);
                       return aGot != bGot;
                   },
                   std::chrono::seconds(5))) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("Targeted binary was not received by exactly one client.");
    }

    if (!server.disconnectClient(targetClientId)) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("Server failed to disconnect target client.");
    }

    if (!waitUntil(state,
                   [&]() {
                       return server.getOnlineCount() == 1 &&
                              !server.getDisconnectHistory(1).empty();
                   },
                   std::chrono::seconds(5))) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("Server count or disconnect history was not updated after disconnect.");
    }

    const auto history = server.getDisconnectHistory(10);
    const bool hasTargetHistory = std::any_of(
        history.begin(),
        history.end(),
        [&](const WebSocketServerModule::DisconnectRecord& record) {
            return record.clientId == targetClientId;
        });
    if (!hasTargetHistory) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("Disconnect history does not contain the target client.");
    }

    const size_t oldErrorCount = [&]() {
        std::lock_guard<std::mutex> lock(state.mutex);
        return state.serverErrors.size();
    }();
    server.sendText(999999, "missing-client");
    if (!waitUntil(state,
                   [&]() {
                       return state.serverErrors.size() > oldErrorCount;
                   },
                   std::chrono::seconds(3))) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("Missing client send path did not trigger error callback.");
    }

    clientA.stop();
    clientB.stop();
    server.stop();
    if (serverThread.joinable()) {
        serverThread.join();
    }

    if (!runReturned.load()) {
        return fail("Server thread did not exit normally after stop.");
    }

    if (!runResult.load()) {
        return fail("Server run() returned false.");
    }

    server.clearDisconnectHistory();
    if (!server.getDisconnectHistory().empty()) {
        return fail("clearDisconnectHistory() did not clear history.");
    }

    std::cout << "[PASS] NetworkCore integration self-test passed\n";
    return true;
}

} // namespace

int main()
{
    ix::initNetSystem();
    const bool ok = runIntegrationTest();
    ix::uninitNetSystem();
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
