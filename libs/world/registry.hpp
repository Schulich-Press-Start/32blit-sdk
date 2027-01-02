/// @file registry.hpp
/// @brief Component registry: the names, sizes and fields of component types.
///
/// A component is a plain struct. `SDK_COMPONENT` records its name and the
/// name, type and offset of each field, so tools that know nothing about the
/// type can still read and write it: the editor's inspector, the console, and
/// scene files.
///
/// ```cpp
/// struct Transform2D { float x, y, rotation; };
/// SDK_COMPONENT(Transform2D, x, y, rotation);
/// ```
///
/// Registration happens before main(), into a fixed array that needs no
/// initialisation, so registrars may run in any order. Nothing here allocates.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <type_traits>

namespace sdk {

  /// @brief Largest number of component types one program may register.
  constexpr int max_components = 64;

  /// @brief Largest number of fields one component may have (the `SDK_COMPONENT` limit).
  /// SDK_COMPONENT counts its arguments with a fixed macro table (SDK_ARG_N / SDK_FE1..32);
  /// raising the limit means extending that table. Scene reading keeps one bit per field, so 32 is
  /// also the most it can tell apart. The widest built-in is Sky3D.
  constexpr int max_component_fields = 32;

  /// @brief Length of a String field, including its terminator.
  /// Strings are names and short keys: 24 bytes keeps Name and similar components small
  /// in fixed pools while fitting 23-character names.
  constexpr int string_field_size = 24;

  /// @brief Length of a Path field, including its terminator.
  /// Paths are project-relative ("assets/ui/menu.ui.json"); 64 bytes fits a few folder levels
  /// without making every sprite component pay for a full filesystem path.
  constexpr int path_field_size = 64;

  /// @brief Copy text into a fixed char buffer and terminate it.
  /// @param field The buffer to fill.
  /// @param capacity Size of the buffer in bytes, including room for the terminator.
  /// @param text The text to copy.
  /// @return false, leaving the buffer unchanged, when the text and its terminator do not fit.
  inline bool set_text(char *field, size_t capacity, std::string_view text) {
    if(text.size() >= capacity) return false;
    if(!text.empty()) std::memcpy(field, text.data(), text.size());
    field[text.size()] = '\0';
    return true;
  }

  /// @brief Copy text into a fixed component string, such as Sprite::clip or Door::scene.
  /// @param field The component's char array.
  /// @param text The text to copy.
  /// @return false, leaving the field unchanged, when the text does not fit.
  template<size_t N> bool set_text(char (&field)[N], std::string_view text) {
    return set_text(field, N, text);
  }

  /// @brief An entity's unique runtime name, used by World::find and scene references.
  struct Name {
    /// @brief The name; empty for unnamed entities.
    char value[string_field_size] = {};
  };
  /// @brief 2D position in world pixels (y down) and rotation in radians.
  struct Transform2D { float x = 0, y = 0, rotation = 0; };
  /** @var Transform2D::x
      @brief Horizontal position in world pixels; x grows to the right. */
  /** @var Transform2D::y
      @brief Vertical position in world pixels; y grows down. */
  /** @var Transform2D::rotation
      @brief Rotation in radians. */

  /// @brief Axis-aligned box in world pixels relative to Transform2D; nonpositive dimensions disable it.
  struct BoxCollider2D {
    float offset_x = 0, offset_y = 0, width = 8, height = 8;
    /// @brief Collision category from 0 to 31, matched by CollisionMask queries; names come from the
    /// project's collision_categories. Values of 32 and above match no query.
    uint32_t category = 0;
    /// @brief The categories this collider detects, one bit per category (bit n selects category n).
    /// It detects another box when this mask has the bit of the other box's category. Queries that
    /// take the collider's own mask (OverlapTracker::update(observer), sweep_entities(world, mover, delta))
    /// use it; queries given an explicit CollisionMask ignore it. The default detects every category.
    uint32_t mask = UINT32_MAX;
  };
  /** @var BoxCollider2D::offset_x
      @brief Left edge relative to Transform2D::x, in world pixels. */
  /** @var BoxCollider2D::offset_y
      @brief Top edge relative to Transform2D::y, in world pixels. */
  /** @var BoxCollider2D::width
      @brief Width in world pixels; zero or less disables the box. */
  /** @var BoxCollider2D::height
      @brief Height in world pixels; zero or less disables the box. */

  /// @brief Project-relative sprite descriptor stem (without .sprite.json) and optional clip name.
  struct Sprite {
    /// @brief Project-relative .sprite.json path without the extension, such as "assets/hero".
    char asset[path_field_size] = {};
    /// @brief Name of the clip to play; empty selects the first clip, or cell 0 when there are none.
    char clip[string_field_size] = {};
    float offset_x = 0, offset_y = 0;
    /// @brief Shared world draw order; smaller values draw nearer the front.
    int32_t layer = 0;
    /// @brief Mirror the frame horizontally.
    bool flip_x = false;
    /// @brief Fraction hidden from the frame's bottom; its top and position stay fixed.
    float clip_bottom = 0;
    /// @brief Hidden sprites are not drawn; the entity's other components, such as its collider, still work.
    bool visible = true;
  };
  /** @var Sprite::offset_x
      @brief Horizontal offset of the frame's top-left from Transform2D, in pixels. */
  /** @var Sprite::offset_y
      @brief Vertical offset of the frame's top-left from Transform2D, in pixels. */

  /// @brief Runtime handle. Only the issuing World accepts it; never persist it.
  struct Entity {
    Entity() = default;
    /// @brief Slot generation; changes each time the slot is reused, which makes old handles stale.
    /// @return The generation, or 0 for an invalid handle.
    uint32_t generation() const { return generation_; }
    /// @brief Slot in the World's entity table.
    /// @return The slot index, below World::capacity(); UINT16_MAX for an invalid handle.
    uint16_t index() const { return index_; }
    /// @brief Test whether the handle was issued by a World (it may still be stale; use World::alive).
    /// @return false for a default-constructed handle.
    explicit operator bool() const { return generation_ != 0; }

  private:
    friend class World;
    Entity(uint32_t generation, uint16_t index, uint32_t world_id)
      : generation_(generation), index_(index), world_id_(world_id) {}
    uint32_t generation_ = 0;
    uint16_t index_ = UINT16_MAX;
    uint32_t world_id_ = 0;
  };

  /// @brief View settings, used only when game code explicitly selects this camera.
  struct Camera2D { bool clamp_to_map = true; Entity follow{}; };
  /** @var Camera2D::clamp_to_map
      @brief Keep the view inside the map (and its connected neighbours); a map smaller than the view is centred. */
  /** @var Camera2D::follow
      @brief Entity whose Transform2D the view centres on; when invalid, the camera's own Transform2D is used. */

  /// @brief Full-screen .ui.json layout drawn over the 2D or 3D world; the game owns its actions.
  /// Smaller layers draw nearer the front. `dim` (0..255) darkens everything behind it.
  /// A visible modal layout takes D-pad/accept input and asks the game to pause the world.
  /// `menu_toggles` shows and hides the layout with the MENU button.
  struct ScreenUi {
    /// @brief Project-relative .ui.json layout.
    char asset[path_field_size] = {};
    /// @brief Draw order among layouts; smaller values draw nearer the front.
    int32_t layer = 0;
    /// @brief How much to darken everything drawn behind the layout, from 0 (not at all) to 255.
    uint32_t dim = 0;
    bool visible = true, interactive = true, modal = false, menu_toggles = false;
  };
  /** @var ScreenUi::visible
      @brief Draw the layout and let it take input. */
  /** @var ScreenUi::interactive
      @brief Let the layout take pointer input (and navigation input when modal). */
  /** @var ScreenUi::modal
      @brief While visible, take all navigation input and report that the world should pause. */
  /** @var ScreenUi::menu_toggles
      @brief Show and hide the layout with the MENU button, resetting focus when shown. */

  /// @brief Prepared .vfx.json emitters at Transform2D; state belongs to this entity.
  struct ParticleEmitter2D {
    /// @brief Project-relative .vfx.json whose particle layers this entity emits.
    char asset[path_field_size] = {};
    /// @brief Draw order shared with sprites and map layers; smaller values draw nearer the front.
    int32_t layer = 0;
    /// @brief Random seed; changing it while emitting restarts the emitter.
    uint32_t seed = 1;
    /// @brief Emit new particles; false stops new births while existing particles finish.
    bool emitting = true;
  };

  /// @brief Prepared .vfx.json composition at Transform2D. Toggle playing to restart.
  struct Vfx2D {
    /// @brief Project-relative .vfx.json to play.
    char asset[path_field_size] = {};
    /// @brief Draw order shared with sprites and map layers; smaller values draw nearer the front.
    int32_t layer = 0;
    /// @brief Play the effect; a change from false to true restarts it, and false stops it.
    bool playing = true;
  };

  /// @brief Scene-authored travel target, entered by walking into this entity's BoxCollider2D.
  /// A door with an empty scene or arrival is inert. Use DoorTracker to find entered doors.
  struct Door {
    /// @brief Project-relative .scene to load.
    char scene[path_field_size] = {};
    /// @brief Name of the entity in that scene where the traveller arrives.
    char arrival[string_field_size] = {};
  };

  /// @brief The types a component field may have.
  enum class FieldType : uint8_t {
    Bool,
    Int32,
    UInt32,
    Float,
    /// @brief char[string_field_size]
    String,
    /// @brief Contextual reference, resolved by the scene codec.
    Entity,
    /// @brief char[path_field_size], a project-relative path or empty.
    Path,
  };

  /// @brief Optional named values for a uint32-backed enum; stored as ordinary numeric scene fields.
  struct FieldChoice {
    /// @brief The stored number.
    uint32_t value;
    /// @brief The name the editor shows for it.
    const char *name;
  };

  /// @brief One field of a component: what it is called, what it holds, where it sits.
  struct FieldInfo {
    /// @brief Field name, as written in scene files.
    const char *name;
    /// @brief What the field holds.
    FieldType type;
    /// @brief Byte offset of the field in the component struct.
    uint16_t offset;
    /// @brief Named values for an enum field, or nullptr.
    const FieldChoice *choices = nullptr;
    /// @brief Number of entries in choices.
    uint8_t choice_count = 0;
  };

  /// @brief One registered component type.
  struct ComponentInfo {
    /// @brief Type name, as written in scene files, such as "Transform2D".
    const char *name;
    /// @brief Registration order, stable within one program.
    uint16_t id;
    /// @brief sizeof the struct, for copying one without knowing its type.
    uint16_t size;
    /// @brief The registered fields, in registration order.
    const FieldInfo *fields;
    /// @brief Number of entries in fields.
    uint8_t field_count;
    /// @brief True for the SDK's own components: those declared directly in namespace sdk.
    /// The editor back-fills these into older project registries, so adding a built-in
    /// needs only its SDK_COMPONENT line.
    bool builtin = false;
  };

  /// @cond INTERNAL
  // Found only by argument-dependent lookup, so it matches types declared directly in
  // namespace sdk and not types in a game that has `using namespace sdk`.
  template<class T> constexpr bool sdk_builtin_component(const T *, int) { return true; }
  /// @endcond

  /// @brief Buffer capacity sufficient for a formatted field value and its terminator.
  constexpr int max_value_text = path_field_size;

  /// @brief Storage size of a String or Path field, including the terminator.
  /// @param type The field's type.
  /// @return Bytes of storage; zero for other types.
  constexpr int text_field_size(FieldType type) {
    return type == FieldType::String ? string_field_size : type == FieldType::Path ? path_field_size : 0;
  }

  /// @brief Check path syntax only, not existence or the resolution of symlinks.
  /// @param path Path to check.
  /// @return true for a nonempty path of `/`-separated parts with no empty, `.` or `..` part,
  ///   and no control character, backslash or colon (so no root or drive).
  bool valid_project_relative_path(std::string_view path);

  /// @brief Read a field value from text.
  ///
  /// Accepts `true`, `false`, `1` and `0` for Bool, base-ten digits for the
  /// integers, and any finite form `std::from_chars` reads for Float; `inf` and
  /// `nan` are refused, because no game value is either and a nan spreads
  /// silently. The whole of `text` must be the value. String and Path values
  /// must fit their storage, including the terminator; a nonempty Path must
  /// use project-relative syntax. An empty Path clears the field.
  ///
  /// @param type The field's type.
  /// @param text Terminated text to read.
  /// @param dst Storage for the field's own type, at least as large as it.
  /// @return false if the text isn't a valid value of this type, leaving `dst` untouched.
  bool parse_value(FieldType type, const char *text, void *dst);

  /// @brief Write a field value as text, in the shortest form that reads back
  ///        as the same value.
  ///
  /// @param type The field's type.
  /// @param src Storage of that type.
  /// @param buf Always terminated when this succeeds; needs max_value_text to fit any value.
  /// @return Bytes written, not counting the terminator, or -1 on invalid input or insufficient space.
  /// @param cap Size of buf in bytes.
  int format_value(FieldType type, const void *src, char *buf, int cap);

  /// @brief The name of a field type, for error messages: "bool", "int32", ...
  /// @param type The type.
  /// @return A static string.
  const char *field_type_name(FieldType type);

  /// @brief Find a registered component by name (case-sensitive).
  /// @param name Component name, or null.
  /// @return The component, or nullptr.
  const ComponentInfo *find_component(const char *name);

  /// @brief Find a registered component by id.
  /// @param id Registration id.
  /// @return The component, or nullptr when id is not below component_count().
  const ComponentInfo *component_by_id(uint16_t id);

  /// @brief Find a field by its exact name.
  /// @param component The component to search.
  /// @param name Field name.
  /// @return The field, or nullptr.
  const FieldInfo *find_field(const ComponentInfo &component, const char *name);

  /// @brief How many component types are registered.
  /// @return The count; ids run from 0 to count - 1.
  uint16_t component_count();

  /// @brief A component name registered twice. The second registration is refused, and its type has
  /// no component_info(). GameScene::open() fails while this is set, because scenes would bind the
  /// name to whichever registered first. A game's own `Door` clashes with the built-in sdk::Door.
  /// @return The first refused name, or nullptr when every name is unique.
  const char *duplicate_component_name();

  namespace detail {
    /// @brief Maps a C++ field type to a FieldType. A field of any other type fails to compile.
    template<class T> struct field_type_of;
    template<> struct field_type_of<bool>     { static constexpr FieldType value = FieldType::Bool; };
    template<> struct field_type_of<int32_t>  { static constexpr FieldType value = FieldType::Int32; };
    template<> struct field_type_of<uint32_t> { static constexpr FieldType value = FieldType::UInt32; };
    template<> struct field_type_of<float>    { static constexpr FieldType value = FieldType::Float; };
    template<> struct field_type_of<Entity>   { static constexpr FieldType value = FieldType::Entity; };

    template<size_t N> struct field_type_of<char[N]> {
      static_assert(N == string_field_size || N == path_field_size,
                    "text fields must use char[sdk::string_field_size] or char[sdk::path_field_size]");
      static constexpr FieldType value = N == path_field_size ? FieldType::Path : FieldType::String;
    };

    template<class T> struct field_choices_of {
      static constexpr const FieldChoice *values = nullptr;
      static constexpr uint8_t count = 0;
    };

    template<class T> constexpr FieldType type_of() {
      static_assert(!std::is_const_v<T> && !std::is_volatile_v<T>, "registered fields must be writable and non-volatile");
      if constexpr(std::is_enum_v<T>) {
        static_assert(std::is_same_v<std::underlying_type_t<T>, uint32_t>,
                      "registered enums must use uint32_t storage");
        return FieldType::UInt32;
      } else {
        return field_type_of<T>::value;
      }
    }

    template<class T> inline const ComponentInfo *registered_component = nullptr;

    /// @brief Fallback found by ordinary lookup: a component outside namespace sdk is not built-in.
    template<class T> constexpr bool sdk_builtin_component(const T *, long) { return false; }
    /// @brief Whether T is one of the SDK's built-in components (declared directly in namespace sdk).
    template<class T> constexpr bool builtin_component_type() {
      return sdk_builtin_component(static_cast<const T *>(nullptr), 0);
    }

    /// @brief Adds one component to the registry when its program starts.
    struct ComponentRegistrar {
      ComponentInfo info;
      /// @brief Register `info` at static-initialisation time and publish it through type_info.
      ComponentRegistrar(const char *name, uint16_t size, const FieldInfo *fields, uint8_t field_count,
                         bool builtin, const ComponentInfo *&type_info);
    };
  }

  /// @brief Metadata for a C++ type registered with SDK_COMPONENT.
  /// @return The component, or nullptr when T is not registered.
  template<class T> const ComponentInfo *component_info() {
    return detail::registered_component<T>;
  }
}

/// @cond INTERNAL
// Calls `m(Type, field)` for each field. The SDK_EXPAND indirection is what
// makes this work on MSVC's traditional preprocessor, which expands __VA_ARGS__
// as a single token without it. Builds with /Zc:preprocessor too.
#define SDK_EXPAND(x) x
#define SDK_CONCAT_(a, b) a##b
#define SDK_CONCAT(a, b) SDK_CONCAT_(a, b)

#define SDK_ARG_N(_1, _2, _3, _4, _5, _6, _7, _8, _9, _10, _11, _12, _13, _14, _15, _16, _17, _18, _19, _20, _21, _22, _23, _24, _25, _26, _27, _28, _29, _30, _31, _32, N, ...) N
#define SDK_NARG(...) SDK_EXPAND(SDK_ARG_N(__VA_ARGS__, 32, 31, 30, 29, 28, 27, 26, 25, 24, 23, 22, 21, 20, 19, 18, 17, 16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1))

#define SDK_FE1(m, T, a) m(T, a)
#define SDK_FE2(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE1(m, T, __VA_ARGS__))
#define SDK_FE3(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE2(m, T, __VA_ARGS__))
#define SDK_FE4(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE3(m, T, __VA_ARGS__))
#define SDK_FE5(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE4(m, T, __VA_ARGS__))
#define SDK_FE6(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE5(m, T, __VA_ARGS__))
#define SDK_FE7(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE6(m, T, __VA_ARGS__))
#define SDK_FE8(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE7(m, T, __VA_ARGS__))
#define SDK_FE9(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE8(m, T, __VA_ARGS__))
#define SDK_FE10(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE9(m, T, __VA_ARGS__))
#define SDK_FE11(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE10(m, T, __VA_ARGS__))
#define SDK_FE12(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE11(m, T, __VA_ARGS__))
#define SDK_FE13(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE12(m, T, __VA_ARGS__))
#define SDK_FE14(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE13(m, T, __VA_ARGS__))
#define SDK_FE15(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE14(m, T, __VA_ARGS__))
#define SDK_FE16(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE15(m, T, __VA_ARGS__))
#define SDK_FE17(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE16(m, T, __VA_ARGS__))
#define SDK_FE18(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE17(m, T, __VA_ARGS__))
#define SDK_FE19(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE18(m, T, __VA_ARGS__))
#define SDK_FE20(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE19(m, T, __VA_ARGS__))
#define SDK_FE21(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE20(m, T, __VA_ARGS__))
#define SDK_FE22(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE21(m, T, __VA_ARGS__))
#define SDK_FE23(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE22(m, T, __VA_ARGS__))
#define SDK_FE24(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE23(m, T, __VA_ARGS__))
#define SDK_FE25(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE24(m, T, __VA_ARGS__))
#define SDK_FE26(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE25(m, T, __VA_ARGS__))
#define SDK_FE27(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE26(m, T, __VA_ARGS__))
#define SDK_FE28(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE27(m, T, __VA_ARGS__))
#define SDK_FE29(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE28(m, T, __VA_ARGS__))
#define SDK_FE30(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE29(m, T, __VA_ARGS__))
#define SDK_FE31(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE30(m, T, __VA_ARGS__))
#define SDK_FE32(m, T, a, ...) m(T, a) SDK_EXPAND(SDK_FE31(m, T, __VA_ARGS__))

#define SDK_FOR_EACH_FIELD(m, T, ...) SDK_EXPAND(SDK_CONCAT(SDK_FE, SDK_NARG(__VA_ARGS__))(m, T, __VA_ARGS__))

#define SDK_FIELD_INFO(T, field) \
  ::sdk::FieldInfo{#field, ::sdk::detail::type_of<decltype(T::field)>(), \
                   static_cast<uint16_t>(offsetof(T, field)), \
                   ::sdk::detail::field_choices_of<decltype(T::field)>::values, \
                   ::sdk::detail::field_choices_of<decltype(T::field)>::count},
/// @endcond

/// @brief Register a component type and its fields.
///
/// Write it once, at namespace scope, in the source file that defines the
/// struct: `SDK_COMPONENT(Transform2D, x, y, rotation);`. Up to
/// sdk::max_component_fields fields, each of a type sdk::FieldType covers.
#define SDK_COMPONENT(T, ...)                                                                  \
  static_assert(std::is_standard_layout_v<T>, #T " must be a standard-layout struct");         \
  static_assert(sizeof(T) <= UINT16_MAX, #T " exceeds the component size limit");               \
  static_assert(SDK_NARG(__VA_ARGS__) <= ::sdk::max_component_fields,                          \
                #T " has more fields than sdk::max_component_fields");                         \
  static const ::sdk::FieldInfo sdk_fields_##T[] = {                                           \
    SDK_FOR_EACH_FIELD(SDK_FIELD_INFO, T, __VA_ARGS__)                                         \
  };                                                                                           \
  static const ::sdk::detail::ComponentRegistrar sdk_registrar_##T {                           \
    #T, sizeof(T), sdk_fields_##T,                                                             \
    static_cast<uint8_t>(sizeof(sdk_fields_##T) / sizeof(::sdk::FieldInfo)),                     \
    ::sdk::detail::builtin_component_type<T>(),                                                \
    ::sdk::detail::registered_component<T>                                                     \
  }
