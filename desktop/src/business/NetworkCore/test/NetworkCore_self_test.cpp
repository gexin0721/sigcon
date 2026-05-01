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
#include <functional>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

/*
废弃说明：
1. 该文件是之前测试编写和注释试验过程中留下的旧版本。
2. 当前它不再参与编译，仅作为历史保留文件存在。
3. 真正参与构建和运行的测试入口文件是：
   desktop/src/business/NetworkCore/test/NetworkCore_self_test_main.cpp
4. 如果后续继续维护测试，请优先修改上面的 *_main.cpp 文件。
*/

#if 0

/*
做什么：
1. 对 NetworkCore 模块做端到端集成自测，而不是只做接口级“能调用”验证。
2. 重点覆盖真实 WebSocket 服务端最核心的能力：连接建立、消息收发、广播、定向发送、主动断开、历史记录、错误回调。

怎么做：
1. 在同一个进程里启动 WebSocketServerModule，并放到独立线程运行，模拟真实服务端生命周期。
2. 使用两个真实 IXWebSocket 客户端连接本地环回地址，而不是手写假对象或桩对象。
3. 通过条件变量等待异步事件到达，再对共享状态做断言，避免用硬编码 sleep 代替同步机制。
4. 每完成一个测试阶段，就立即校验该阶段结果；一旦失败，立刻停掉客户端与服务端，避免后续阶段污染现场。

为什么：
1. 这个模块的风险点不在“函数是否存在”，而在“多线程回调、真实网络连接、消息投递、状态维护是否一致”。
2. 如果只做假对象测试，很容易漏掉 run/stop 生命周期、回调线程、连接状态更新、断开历史记录等真实交互问题。
3. 后续若有人扩展该模块，此文件也应作为“最小能力验收清单”，因此需要把思路和验证依据写清楚。

前置条件与限制：
1. 需要本地 IXWebSocket 依赖完整存在，否则该测试只能保留源码，无法实际编译运行。
2. 该测试依赖本机可用的本地环回网络与临时端口，不适合在严格禁网但连环回也被拦截的特殊环境执行。
3. 回调来自网络线程，因此这里所有共享测试状态都必须受互斥锁保护，不能直接无锁读写。
*/

namespace {

using networkcore::WebSocketServerModule;

#if 0
struct ServerMessageEvent {
    // 记录“服务端收到客户端消息”这一事实。
    // 之所以单独建结构体，而不是只记字符串，是因为这里既要保留 clientId，
    // 又要同时支持文本与二进制两种消息形态。
    int clientId = 0;
    std::vector<uint8_t> data;
    bool isBinary = false;
};

struct DisconnectEvent {
    // 记录服务端 onDisconnect 回调的结果，用于后面确认主动断开或远端断开确实被模块捕获。
    int clientId = 0;
    std::string reason;
};

struct ClientEventState {
    // 记录单个测试客户端侧观察到的全部事件。
    // opened/closed 用来判断连接生命周期是否正常；
    // textMessages/binaryMessages 用来判断服务端发送是否命中正确对象；
    // errors 用来保留客户端层面的故障线索，方便后续定位连接失败原因。
    bool opened = false;
    bool closed = false;
    std::vector<std::string> textMessages;
    std::vector<std::vector<uint8_t>> binaryMessages;
    std::vector<std::string> errors;
};

struct SharedState {
    // 这是整个测试的共享观测区。
    // 所有来自服务端线程、客户端网络线程的异步回调，都会把结果汇总到这里。
    // 这样主测试流程就只需要围绕这一份状态做等待和断言，避免测试逻辑散落。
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
    // 任何异步事件落地后都统一唤醒等待方，减少遗漏 notify 的风险。
    state.cv.notify_all();
}

template <typename Predicate>
bool waitUntil(SharedState& state,
               Predicate predicate,
               std::chrono::milliseconds timeout)
{
    // 统一的异步等待工具：
    // 1. 避免每个阶段各自重复写 wait_for 模板代码。
    // 2. 显式传入超时时间，防止网络异常时测试无限挂死。
    // 3. 谓词在锁保护下执行，保证读取到的共享状态是一致视图。
    std::unique_lock<std::mutex> lock(state.mutex);
    return state.cv.wait_for(lock, timeout, [&]() { return predicate(); });
}

bool fail(const std::string& message)
{
    // 统一失败出口，确保失败信息格式一致，后续 CI 或人工查看日志都更容易定位。
    std::cout << "[FAIL] " << message << "\n";
    return false;
}

std::string bytesToString(const std::vector<uint8_t>& data)
{
    // 服务端 onMessage 回调统一把消息转成字节数组，因此测试阶段若要拿它和文本比对，
    // 需要显式转回字符串。
    return std::string(data.begin(), data.end());
}

std::string bytesToBinaryPayload(const std::vector<uint8_t>& data)
{
    // IXWebSocket 客户端 sendBinary 发送接口接收的是二进制字符串视图，
    // 因此这里做一次显式转换，避免 vector<uint8_t> 直接传参带来接口不匹配。
    return std::string(reinterpret_cast<const char*>(data.data()), data.size());
}

void attachClientCallbacks(ix::WebSocket& client,
                           ClientEventState& clientState,
                           SharedState& sharedState,
                           const std::string& clientName)
{
    // 把客户端可观察到的网络事件统一挂到共享状态上。
    // 这样后面验证“广播是否两个都收到”“定向发送是否只有一个收到”时，
    // 就不需要把断言逻辑塞进回调内部，能保持主流程更清晰。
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
#endif

struct ServerMessageEvent {
    // 记录服务端观察到的一次消息事件。
    int clientId = 0;
    std::vector<uint8_t> data;
    bool isBinary = false;
};

struct DisconnectEvent {
    // 记录服务端观察到的一次断开事件。
    int clientId = 0;
    std::string reason;
};

struct ClientEventState {
    // 记录单个测试客户端观察到的生命周期、消息和错误。
    bool opened = false;
    bool closed = false;
    std::vector<std::string> textMessages;
    std::vector<std::vector<uint8_t>> binaryMessages;
    std::vector<std::string> errors;
};

struct SharedState {
    // 所有异步回调都汇总到这里，主测试线程只读取这一份共享状态。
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

#if 0
bool runIntegrationTest()
{
    // 测试主流程按阶段推进：
    // 1. 起服务端
    // 2. 起两个真实客户端并等待连接完成
    // 3. 验证客户端 -> 服务端消息路径
    // 4. 验证服务端 -> 客户端广播与定向路径
    // 5. 验证主动断开与断开历史
    // 6. 验证错误路径与资源回收
    SharedState state;
    const int port = makeTestPort();
    std::atomic<bool> runReturned{false};
    std::atomic<bool> runResult{false};

    // 构造被测服务端，并把所有回调都汇聚到 SharedState。
    // 这样测试线程后续只面对一份状态，而不直接依赖回调执行顺序。
    WebSocketServerModule server(
        port,
        [&state](int clientId, const std::vector<uint8_t>& data, bool isBinary) {
            {
                std::lock_guard<std::mutex> lock(state.mutex);
                state.serverMessages.push_back(ServerMessageEvent{clientId, data, isBinary});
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
                state.disconnects.push_back(DisconnectEvent{clientId, reason});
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

    // 给服务端一点启动窗口，让 listen/start/wait 进入稳定阶段。
    // 这里仍保留短暂 sleep，但真正的状态判断依赖后续条件变量等待，而不是靠 sleep 判定成功。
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

    // 第一阶段：等待两个客户端都完成连接。
    // 这里同时要求：
    // 1. 服务端侧收到了两个 onConnect
    // 2. 两个客户端侧都收到了 Open 事件
    // 这样可以避免只从单侧观察导致“半连通”误判。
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
        return fail("两个客户端未在预期时间内完成连接，无法继续验证模块能力。");
    }

    // 第二阶段：服务端内部在线数必须同步为 2。
    // 若这里失败，通常说明模块在 onConnect 后没有正确维护 m_clients。
    if (server.getOnlineCount() != 2) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("服务端在线客户端数量不是 2。");
    }

    const std::string textFromClient = "hello-from-clientA";
    // 第三阶段：验证客户端文本 -> 服务端 onMessage 路径。
    auto sendTextResult = clientA.send(textFromClient);
    if (!sendTextResult.success) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("clientA 文本发送失败。");
    }

    // 服务端收到的文本消息会以字节数组进入回调，这里显式转回字符串比对。
    // 若这里失败，通常意味着 onMessage 未触发、文本被错误标记成二进制，或消息内容被破坏。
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
        return fail("服务端未收到 clientA 的文本消息。");
    }

    const std::vector<uint8_t> binaryFromClient{1, 2, 3, 4, 5};
    // 第四阶段：验证客户端二进制 -> 服务端 onMessage 路径。
    auto sendBinaryResult = clientB.sendBinary(bytesToBinaryPayload(binaryFromClient));
    if (!sendBinaryResult.success) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("clientB 二进制发送失败。");
    }

    // 若这里失败，通常说明 msg->binary 标志、二进制内容保真或回调派发链路存在问题。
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
        return fail("服务端未收到 clientB 的二进制消息。");
    }

    const std::string broadcastText = "broadcast-text";
    // 第五阶段：验证服务端广播文本能力。
    // sendText(0, ...) 的约定是广播到全部在线客户端，因此返回值应为 2。
    if (server.sendText(0, broadcastText) != 2) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("服务端广播文本返回值不是 2。");
    }

    // 这里必须两个客户端都收到，才能证明广播路径和客户端快照遍历逻辑成立。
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
        return fail("广播文本没有被两个客户端都收到。");
    }

    // 第六阶段：验证在线客户端 ID 列表。
    // 这个接口后面会作为定向发送目标来源，因此先确保它本身有效。
    const auto onlineClients = server.getOnlineClients();
    if (onlineClients.size() != 2) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("服务端在线客户端 ID 列表数量不是 2。");
    }

    const int targetClientId = onlineClients.front();
    const std::string targetedText = "target-only-text";
    // 第七阶段：验证服务端定向文本发送。
    // 只要目标存在，返回值必须是 1，表示精确命中一个客户端。
    if (server.sendText(targetClientId, targetedText) != 1) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("服务端定向文本发送返回值不是 1。");
    }

    // 这里不是检查“某一个指定实例”收到，而是检查“只收到一边”。
    // 原因是 clientId 到 clientA/clientB 的映射由连接先后决定，测试不应硬编码它们的对应关系。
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
        return fail("定向文本发送没有表现出“仅单个客户端收到”的行为。");
    }

    const std::vector<uint8_t> targetedBinary{9, 8, 7, 6};
    // 第八阶段：验证服务端定向二进制发送，与文本路径分开测，避免一个接口正确掩盖另一个接口问题。
    if (server.sendBinary(targetClientId, targetedBinary) != 1) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("服务端定向二进制发送返回值不是 1。");
    }

    // 同样只要求“恰好一边收到”，以验证定向行为，而不绑定具体客户端实例。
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
        return fail("定向二进制发送没有表现出“仅单个客户端收到”的行为。");
    }

    // 第九阶段：验证服务端主动断开客户端能力。
    // 若 disconnectClient 返回 false，说明模块内部查找客户端或 close 调用路径有问题。
    if (!server.disconnectClient(targetClientId)) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("服务端主动断开客户端失败。");
    }

    // 主动断开后，同时检查两个结果：
    // 1. 在线数量从 2 变为 1
    // 2. 断开历史里已经有记录
    // 这样能同时覆盖状态维护与历史记录两个维度。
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
        return fail("服务端主动断开后，在线数量或断开历史没有及时更新。");
    }

    // 第十阶段：验证断开历史里确实记录到了刚才被主动断开的 clientId，
    // 防止只是“有历史”，但写进去的是错对象。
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
        return fail("断开历史中没有记录被主动断开的客户端。");
    }

    // 第十一阶段：验证错误路径。
    // 这里故意对一个不存在的 clientId 发送消息，期望模块走 onError，而不是静默失败。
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
        return fail("缺失客户端发送路径没有触发错误回调。");
    }

    // 第十二阶段：统一释放客户端与服务端资源，验证 run()/stop()/wait() 生命周期闭环能正常退出。
    clientA.stop();
    clientB.stop();
    server.stop();
    if (serverThread.joinable()) {
        serverThread.join();
    }

    if (!runReturned.load()) {
        return fail("服务端线程在 stop 后没有正常退出。");
    }

    if (!runResult.load()) {
        return fail("服务端 run() 返回 false。");
    }

    // 最后再验证一次历史清理接口，确保管理类接口不是“只能写不能清”。
    server.clearDisconnectHistory();
    if (!server.getDisconnectHistory().empty()) {
        return fail("clearDisconnectHistory() 未清空断开历史。");
    }

    std::cout << "[PASS] NetworkCore 集成自测通过\n";
    return true;
}

#endif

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
        return fail("两个客户端未在预期时间内完成连接，无法继续验证模块能力。");
    }

    if (server.getOnlineCount() != 2) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("服务端在线客户端数量不是 2。");
    }

    const std::string textFromClient = "hello-from-clientA";
    auto sendTextResult = clientA.send(textFromClient);
    if (!sendTextResult.success) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("clientA 文本发送失败。");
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
        return fail("服务端未收到 clientA 的文本消息。");
    }

    const std::vector<uint8_t> binaryFromClient{1, 2, 3, 4, 5};
    auto sendBinaryResult = clientB.sendBinary(bytesToBinaryPayload(binaryFromClient));
    if (!sendBinaryResult.success) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("clientB 二进制发送失败。");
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
        return fail("服务端未收到 clientB 的二进制消息。");
    }

    const std::string broadcastText = "broadcast-text";
    if (server.sendText(0, broadcastText) != 2) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("服务端广播文本返回值不是 2。");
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
        return fail("广播文本没有被两个客户端都收到。");
    }

    const auto onlineClients = server.getOnlineClients();
    if (onlineClients.size() != 2) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("服务端在线客户端 ID 列表数量不是 2。");
    }

    const int targetClientId = onlineClients.front();
    const std::string targetedText = "target-only-text";
    if (server.sendText(targetClientId, targetedText) != 1) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("服务端定向文本发送返回值不是 1。");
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
        return fail("定向文本发送没有表现出仅单个客户端收到的行为。");
    }

    const std::vector<uint8_t> targetedBinary{9, 8, 7, 6};
    if (server.sendBinary(targetClientId, targetedBinary) != 1) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("服务端定向二进制发送返回值不是 1。");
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
        return fail("定向二进制发送没有表现出仅单个客户端收到的行为。");
    }

    if (!server.disconnectClient(targetClientId)) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("服务端主动断开客户端失败。");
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
        return fail("服务端主动断开后，在线数量或断开历史没有及时更新。");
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
        return fail("断开历史中没有记录被主动断开的客户端。");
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
        return fail("缺失客户端发送路径没有触发错误回调。");
    }

    clientA.stop();
    clientB.stop();
    server.stop();
    if (serverThread.joinable()) {
        serverThread.join();
    }

    if (!runReturned.load()) {
        return fail("服务端线程在 stop 后没有正常退出。");
    }

    if (!runResult.load()) {
        return fail("服务端 run() 返回 false。");
    }

    server.clearDisconnectHistory();
    if (!server.getDisconnectHistory().empty()) {
        return fail("clearDisconnectHistory() 未清空断开历史。");
    }

    std::cout << "[PASS] NetworkCore 集成自测通过\n";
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
#endif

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
        return fail("两个客户端未在预期时间内完成连接，无法继续验证模块能力。");
    }

    if (server.getOnlineCount() != 2) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("服务端在线客户端数量不是 2。");
    }

    const std::string textFromClient = "hello-from-clientA";
    auto sendTextResult = clientA.send(textFromClient);
    if (!sendTextResult.success) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("clientA 文本发送失败。");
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
        return fail("服务端未收到 clientA 的文本消息。");
    }

    const std::vector<uint8_t> binaryFromClient{1, 2, 3, 4, 5};
    auto sendBinaryResult = clientB.sendBinary(bytesToBinaryPayload(binaryFromClient));
    if (!sendBinaryResult.success) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("clientB 二进制发送失败。");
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
        return fail("服务端未收到 clientB 的二进制消息。");
    }

    const std::string broadcastText = "broadcast-text";
    if (server.sendText(0, broadcastText) != 2) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("服务端广播文本返回值不是 2。");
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
        return fail("广播文本没有被两个客户端都收到。");
    }

    const auto onlineClients = server.getOnlineClients();
    if (onlineClients.size() != 2) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("服务端在线客户端 ID 列表数量不是 2。");
    }

    const int targetClientId = onlineClients.front();
    const std::string targetedText = "target-only-text";
    if (server.sendText(targetClientId, targetedText) != 1) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("服务端定向文本发送返回值不是 1。");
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
        return fail("定向文本发送没有表现出仅单个客户端收到的行为。");
    }

    const std::vector<uint8_t> targetedBinary{9, 8, 7, 6};
    if (server.sendBinary(targetClientId, targetedBinary) != 1) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("服务端定向二进制发送返回值不是 1。");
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
        return fail("定向二进制发送没有表现出仅单个客户端收到的行为。");
    }

    if (!server.disconnectClient(targetClientId)) {
        clientA.stop();
        clientB.stop();
        server.stop();
        if (serverThread.joinable()) serverThread.join();
        return fail("服务端主动断开客户端失败。");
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
        return fail("服务端主动断开后，在线数量或断开历史没有及时更新。");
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
        return fail("断开历史中没有记录被主动断开的客户端。");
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
        return fail("缺失客户端发送路径没有触发错误回调。");
    }

    clientA.stop();
    clientB.stop();
    server.stop();
    if (serverThread.joinable()) {
        serverThread.join();
    }

    if (!runReturned.load()) {
        return fail("服务端线程在 stop 后没有正常退出。");
    }

    if (!runResult.load()) {
        return fail("服务端 run() 返回 false。");
    }

    server.clearDisconnectHistory();
    if (!server.getDisconnectHistory().empty()) {
        return fail("clearDisconnectHistory() 未清空断开历史。");
    }

    std::cout << "[PASS] NetworkCore 集成自测通过\n";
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
