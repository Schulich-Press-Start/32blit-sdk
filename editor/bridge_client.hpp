#pragma once

#include <nlohmann/json.hpp>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace editor {
  using Json = nlohmann::json;

  /// @brief One request to a running game's debug bridge.
  ///
  /// Set and Ragdoll are UI actions; they and Console use the bridge's console operation.
  enum class Operation { Connect, Disconnect, Entities, Components, Get, Set, Ragdoll, Console, Pause, Step, Resume };

  /// @brief A bridge request handed to BridgeClient::submit().
  struct Request {
    /// What to ask the game.
    Operation operation;
    /// Console command or component name, for the operations that take one.
    std::string text = {};
    /// Loopback TCP port; used by Connect only.
    uint16_t port = 0;
  };

  /// @brief The result of one Request.
  struct Reply {
    /// Operation of the request this answers.
    Operation operation;
    /// The game's JSON reply; empty when the transport failed.
    Json data = {};
    /// Socket, timeout or protocol error; empty on success.
    std::string transport_error = {};
  };

  /// @brief Parses a bridge address. Only loopback is accepted, so the editor never connects off the machine.
  /// @param address Text of the form "127.0.0.1:<port>".
  /// @return The port, or nothing for any other form or for port 0.
  std::optional<uint16_t> bridge_port(std::string_view address);

  /// @brief Talks to a game's debug bridge on a worker thread, so a slow or dead game never blocks a frame.
  class BridgeClient {
  public:
    /// @brief Starts the worker thread.
    /// @param wake Called on the worker thread when a reply, or a lost connection, is ready for take_reply().
    explicit BridgeClient(void (*wake)());
    /// @brief Stops and joins the worker, closing any connection.
    ~BridgeClient();

    /// @brief Queues a request. Only one request is in flight at a time; socket IO and reply parsing happen on the
    /// worker.
    /// @param request Request to send.
    /// @return False when a request is still pending or its reply has not been taken yet; the request is dropped.
    bool submit(Request request);
    /// @brief Takes the reply to the last request, if it has arrived. Call once per frame on the UI thread.
    /// @return The reply, or nothing while the request is still running.
    std::optional<Reply> take_reply();

  private:
    void run();

    void (*const wake_)();
    std::mutex mutex_;
    std::condition_variable changed_;
    std::optional<Request> request_;
    std::optional<Reply> reply_;
    std::atomic<bool> stopping_{false};
    std::thread worker_;
  };
}
