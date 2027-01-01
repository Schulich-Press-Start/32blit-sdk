#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "../bridge_client.hpp"
#include "check.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

namespace {
#ifdef _WIN32
using Socket = SOCKET;
using Length = int;
void close_socket(Socket socket) { closesocket(socket); }
#else
using Socket = int;
using Length = socklen_t;
void close_socket(Socket socket) { close(socket); }
#endif

// A game's end of the bridge: one client, answered by hand.
struct Game {
  Socket listener, client{};
  uint16_t port = 0;
  Game() : listener(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)) {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CHECK(bind(listener, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0);
    CHECK(listen(listener, 1) == 0);
    Length length = sizeof(address);
    CHECK(getsockname(listener, reinterpret_cast<sockaddr *>(&address), &length) == 0);
    port = ntohs(address.sin_port);
  }
  ~Game() {
    close_socket(client);
    close_socket(listener);
  }
  void accept_client() { client = accept(listener, nullptr, nullptr); }
  void write(const std::string &text) { CHECK(send(client, text.data(), int(text.size()), 0) == int(text.size())); }
  std::string read_line() {
    std::string line;
    for(char byte; recv(client, &byte, 1, 0) == 1 && byte != '\n';) line += byte;
    return line;
  }
};

std::atomic<int> wakes{0};
void wake() { ++wakes; }

editor::Reply reply_to(editor::BridgeClient &client) {
  for(int attempt = 0; attempt < 500; ++attempt) {
    if(auto reply = client.take_reply()) return *reply;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  CHECK(!"the bridge client answered");
  return {};
}

// A game logs whenever it likes, and every line is sent to the editor. That must not read as a broken connection.
void game_logs_do_not_break_the_connection() {
  Game game;
  editor::BridgeClient client(wake);
  CHECK(client.submit({editor::Operation::Connect, {}, game.port}));
  game.accept_client();
  game.read_line();
  game.write("{\"log\":\"before\"}\n{\"id\":1,\"ok\":true,\"protocol\":1,\"world\":true,\"title\":\"t\",\"paused\":false}\n{\"log\":\"half ");
  CHECK(reply_to(client).transport_error.empty());
  game.write("a line\"}\n{\"log\":\"idle\"}\n");
  // Longer than the client's idle check.
  std::this_thread::sleep_for(std::chrono::milliseconds(700));
  CHECK(!client.take_reply());
  // Only the reply woke the editor: a game that logs constantly must not keep it drawing.
  CHECK(wakes == 1);
  CHECK(client.submit({editor::Operation::Pause}));
  CHECK(game.read_line().find("\"pause\"") != std::string::npos);
  game.write("{\"log\":\"again\"}\n{\"id\":2,\"ok\":true,\"paused\":true}\n");
  const auto paused = reply_to(client);
  CHECK(paused.transport_error.empty() && paused.data.at("paused") == true);
  // Anything else nobody asked for still ends the connection.
  game.write("{\"id\":9,\"ok\":true}\n");
  const auto lost = reply_to(client);
  CHECK(lost.operation == editor::Operation::Disconnect && !lost.transport_error.empty());
  CHECK(wakes == 3);
}
}

int main() {
#ifdef _WIN32
  WSADATA data;
  CHECK(WSAStartup(MAKEWORD(2, 2), &data) == 0);
#endif
  game_logs_do_not_break_the_connection();
#ifdef _WIN32
  WSACleanup();
#endif
  std::puts("Bridge client tests passed");
}
