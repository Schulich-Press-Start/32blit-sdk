#include <cstdint>

namespace blit {
  /// @brief Test whether another game instance is linked (USB link on 32blit; `--connect` or `--listen` on desktop).
  /// @return true while a peer is connected and multiplayer is enabled.
  bool is_multiplayer_connected();
  /// @brief Start accepting multiplayer connections and messages.
  void enable_multiplayer();
  /// @brief Stop multiplayer and drop the connection.
  void disable_multiplayer();

  /// @brief Send one message to the connected peer. It arrives whole, in order, through the peer's message_received.
  /// Does nothing when no peer is connected.
  /// @param data Bytes to send; sent before the call returns.
  /// @param len Number of bytes.
  void send_message(const uint8_t *data, uint16_t len);

  /// @brief Set this to a function that handles messages from the peer; it is called on the game thread.
  extern void (*&message_received)(const uint8_t *data, uint16_t len);
}