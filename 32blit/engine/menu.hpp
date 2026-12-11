#pragma once

#include <string>

#include "engine/api.hpp"
#include "engine/engine.hpp"
#include "graphics/surface.hpp"

namespace blit {

  /// @brief A scrolling list of labelled items with a title bar, driven by the D-pad and A.
  ///
  /// Derive from Menu and override item_activated() to act on a choice. Call update() from the game's
  /// update() and render() from its render(). The menu draws to blit::screen inside its display rectangle
  /// (the whole screen until set_display_rect() is called).
  class Menu {
  public:
    /// @brief Item id for a separator row: it takes space but has no label and cannot be selected.
    static const uint16_t Separator = 65535;
    /// @brief Reserved id meaning "any item"; not used by Menu itself.
    static const uint16_t AnyId = 65534;

    /// @brief One row of the menu.
    struct Item {
      /// @brief Game-defined identifier passed back through item_activated().
      uint16_t id;
      /// @brief Text to show; nullptr for a separator.
      const char *label;
    };

    /// @brief Create a menu. The items array is not copied and must outlive the menu.
    /// @param title Text for the title bar; the characters must outlive the menu.
    /// @param items Array of rows.
    /// @param num_items Number of rows in `items`.
    /// @param font Font for the title and items.
    Menu(std::string_view title, const Item *items = nullptr, int num_items = 0, const Font &font = minimal_font)
      : title(title), items(items), num_items(num_items), display_rect(0, 0, 0, 0), font(font) {}

    virtual ~Menu() = default;

    /// @brief Draw the menu to blit::screen: background, title bar, footer and the visible items.
    void render() {
      screen.pen = background_colour;
      screen.rectangle(display_rect);
      render_menu();
    }

protected:
    /// @brief Draw the header, footer and visible items; render() calls it after clearing the background.
    virtual void render_menu() {
      int x = display_rect.x;
      int y = display_rect.y;
      int w = display_rect.w;

      // header
      render_header(x, y, w);

      // y region to clip to
      y += header_h;
      int display_height = display_rect.h - (header_h + footer_h);

      // footer
      if(footer_h) {
        render_footer(x, y + display_height, w);
      }

      auto old_clip = screen.clip;
      screen.clip = screen.clip.intersection({x, y, w, display_height});
      y += (int)scroll_offset + margin_y;

      // items
      for(int i = 0; i < num_items; i++) {
        auto &item = items[i];

        if ( item.label != nullptr ) {
          render_item(item, y, i);
        }

        if(item.label != nullptr || item.id == Menu::Separator) {
          y += item_h + item_spacing;
        }
      }

      screen.clip = old_clip;
    }

public:
    /// @brief Handle input and scrolling for one update. D-pad up and down move the selection (repeating every
    /// 200 ms while held, skipping separators); releasing A calls item_activated() for the selected item.
    /// @param time The update's time in milliseconds.
    virtual void update(uint32_t time) {
      // default size
      if(display_rect.w == 0 && display_rect.h == 0) {
        display_rect.w = screen.bounds.w;
        display_rect.h = screen.bounds.h;
      }

      // key repeat for up/down
      const int repeat_ms = 200;
      if(buttons.pressed & (Button::DPAD_UP | Button::DPAD_DOWN))
        repeat_start_time = time - repeat_ms;

      if((time - repeat_start_time) >= repeat_ms) {
        if(buttons & Button::DPAD_UP) {
          do {
            if(--current_item < 0) {
              current_item += num_items;
            }
          } while(items[current_item].label == nullptr );
        } else if(buttons & Button::DPAD_DOWN) {
          do {
            if(++current_item == num_items) {
              current_item = 0;
            }
          } while(items[current_item].label == nullptr );
        }

        repeat_start_time = time;
      }

      if (buttons.released & Button::A) {
        item_activated(items[current_item]);
      }

      // scrolling
      int total_height = num_items * (item_h + item_spacing);
      int display_height = display_rect.h - (header_h + footer_h + margin_y * 2);

      int current_y = current_item * (item_h + item_spacing);
      int target_scroll = display_height / 2 - current_y;

      // clamp
      target_scroll = std::min(0, std::max(-(total_height - display_height), target_scroll));

      scroll_offset += (target_scroll - scroll_offset) * 0.2f;

      update_menu(time);

      update_item(items[current_item]);
    }

    /// @brief Replace the rows and select the first one. The array is not copied.
    /// @param items Array of rows.
    /// @param num_items Number of rows in `items`.
    void set_items(const Item *items, int num_items) {
      this->items = items;
      this->num_items = num_items;
      current_item = 0;
    }

    /// @brief Choose where on the screen the menu draws.
    /// @param rect Rectangle in screen pixels.
    void set_display_rect(Rect rect) {
      display_rect = rect;
    }

    /// @brief Text shown in the title bar.
    std::string_view title;

  protected:
    /// @brief Draw one item row; override to change how items look.
    /// @param item The row to draw.
    /// @param y Top of the row in screen pixels.
    /// @param index Position of the row in the items array.
    virtual void render_item(const Item &item, int y, int index) const {
      Rect item_rect(display_rect.x, y, display_rect.w, item_h);

      // selected item
      if(index == current_item) {
        screen.pen = selected_item_background;
        screen.rectangle(item_rect);
      }

      screen.pen = foreground_colour;
      item_rect.x += item_padding_x;
      item_rect.y += item_adjust_y;
      // adjust for alignment
      item_rect.h += font.spacing_y;
      screen.text(item.label, font, item_rect, true, TextAlign::center_left);
    }

    /// @brief Called once per update() before update_item(); override for whole-menu logic.
    /// @param time The update's time in milliseconds.
    virtual void update_menu(uint32_t time) {}

    /// @brief Called once per update() for the selected item; override to react to the current selection.
    /// @param item The selected row.
    virtual void update_item(const Item &item) {
    }

    /// @brief Called when A is released on an item; override to act on the choice.
    /// @param item The selected row.
    virtual void item_activated(const Item &item) {
    }

    /// @brief Draw the title bar. Overrides should call the base version first: it also clears the bar.
    /// @param x Left edge in screen pixels.
    /// @param y Top edge in screen pixels.
    /// @param w Width in pixels.
    virtual void render_header(int x, int y, int w) {
      screen.pen = header_background;
      Rect header_rect(x, y, w, header_h);
      screen.rectangle(header_rect);

      screen.pen = header_foreground;
      header_rect.x += item_padding_x;
      // adjust for alignment
      header_rect.h += font.spacing_y;
      screen.text(title, font, header_rect, true, TextAlign::center_left);
    }

    /// @brief Draw the footer bar. Overrides should call the base version first: it also clears the bar.
    /// @param x Left edge in screen pixels.
    /// @param y Top edge in screen pixels.
    /// @param w Width in pixels.
    virtual void render_footer(int x, int y, int w) {
      screen.pen = header_background;
      Rect footer_rect(x, y, w, footer_h);
      screen.rectangle(footer_rect);
    }

    const Item *items;
    int num_items;
    int current_item = 0;
    float scroll_offset = 0.0f;

    uint32_t repeat_start_time = 0;

    // layout
    Rect display_rect;
    int header_h = 16, footer_h = 16;
    // margin between items and header
    int margin_y = 5;

    int item_h = 9;
    int item_padding_x = 5;
    // minimal_font y is a bit off
    int item_adjust_y = 1;
    int item_spacing = 1;

    const Font &font;

    // colours
    Pen background_colour = Pen(30,  30,  50, 200);
    Pen foreground_colour = Pen(255, 255, 255);
    Pen selected_item_background = Pen(50,  50,  70);

    Pen header_background = Pen(235, 245, 255);
    Pen header_foreground = Pen(3, 5, 7);
  };
}
