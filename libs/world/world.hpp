#pragma once

#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <new>
#include <tuple>
#include <type_traits>
#include <utility>

#include "registry.hpp"

namespace sdk {

  class ComponentPoolBase;
  template<class T> class ComponentPool;

  /// @brief Fixed entity budget; construction allocates, create/destroy never do.
  /// Non-copyable/non-movable so attached pools keep a stable owner.
  class World {
  public:
    /// @brief Allocate the entity table. Attach pools next, before play.
    /// @param capacity Most entities alive at once.
    explicit World(uint16_t capacity);
    /// @brief Detach every pool; pools may be destroyed before or after the World. Terminates inside each().
    ~World();
    World(const World &) = delete;
    World &operator=(const World &) = delete;
    /// @brief Create an entity, optionally named.
    /// Named creation needs a Name pool and rejects empty, long or duplicate names.
    /// @param name Unique name, or null for an unnamed entity.
    /// @return The new entity, or an invalid handle if the name is rejected or the entity or Name budget is exhausted.
    Entity create(const char *name = nullptr);
    /// @brief Find a live entity by its Name component.
    /// @param name Exact name; empty, too long or embedded-NUL names never match.
    /// @return The named entity, or an invalid handle when there is no match or no Name pool.
    Entity find(std::string_view name) const;
    /// @brief Destroy an entity and remove all its components.
    /// @param entity The entity to destroy.
    /// @return false for an invalid, stale or foreign handle, or during each().
    bool destroy(Entity entity);
    /// @brief Test whether a handle still names a live entity of this World.
    /// @param entity Any handle.
    /// @return false for an invalid, stale (destroyed) or foreign handle.
    bool alive(Entity entity) const;
    /// @brief Look up the live entity at a slot.
    /// @param index Slot index, below capacity().
    /// @return The live handle, or an invalid handle for a dead or out-of-range slot.
    Entity entity_at(uint16_t index) const;
    /// @brief The entity budget given at construction.
    /// @return Most entities alive at once.
    uint16_t capacity() const { return capacity_; }
    /// @brief Count live entities.
    /// @return Entities created and not yet destroyed.
    uint16_t size() const { return count_; }
    /// @brief Report whether every pool attachment succeeded.
    /// A pool attached during a query, a second pool for one registered type, or a
    /// pool larger than the entity budget is left detached and empty instead.
    /// @return false once any attachment to this World has failed; GameScene::open() then fails
    ///   with one logged error instead of running with an empty pool.
    bool valid() const { return !setup_failed_; }
    /// @brief Monotonic count of entity and component-membership changes on this World.
    /// Value edits through component pointers do not change it; systems may skip structural
    /// scans while it is unchanged.
    uint64_t structure_version() const noexcept { return structure_version_; }
    /// @brief Attached typed pool for T, or nullptr when T is unregistered or unattached.
    template<class T> const ComponentPool<T> *component_pool() const noexcept { return typed_pool<T>(); }

    /// @brief Add a registered component by id, or return the existing one.
    /// The value is default-constructed when there is room. Pointers stay valid until the pool changes structurally.
    /// @param entity The entity to extend.
    /// @param component_id Registry id of the component.
    /// @return The component, or nullptr for a missing pool, invalid entity, full pool or type that cannot be default-constructed.
    void *add(Entity entity, uint16_t component_id);
    /// @brief Find a component by registry id.
    /// @param entity The entity to read.
    /// @param component_id Registry id of the component.
    /// @return The component, or nullptr when the entity lacks it or no pool is attached.
    void *get(Entity entity, uint16_t component_id);
    /// @brief Find a component by registry id.
    /// @param entity The entity to read.
    /// @param component_id Registry id of the component.
    /// @return The component, or nullptr when the entity lacks it or no pool is attached.
    const void *get(Entity entity, uint16_t component_id) const;
    /// @brief Remove one component from an entity.
    /// @param entity The entity to change.
    /// @param component_id Registry id of the component.
    /// @return false when the entity lacks the component, the handle is not live, or during each().
    bool remove(Entity entity, uint16_t component_id);

    /// @brief Typed form of add(Entity, uint16_t).
    /// @param entity The entity to extend.
    /// @return The component, or nullptr as for the id form.
    template<class T> T *add(Entity entity) {
      const auto *info = component_info<T>();
      return info ? static_cast<T *>(add(entity, info->id)) : nullptr;
    }
    /// @brief Typed form of get(Entity, uint16_t).
    /// @param entity The entity to read.
    /// @return The component, or nullptr when absent.
    template<class T> T *get(Entity entity) {
      const auto *info = component_info<T>();
      return info ? static_cast<T *>(get(entity, info->id)) : nullptr;
    }
    /// @brief Typed form of get(Entity, uint16_t) const.
    /// @param entity The entity to read.
    /// @return The component, or nullptr when absent.
    template<class T> const T *get(Entity entity) const {
      const auto *info = component_info<T>();
      return info ? static_cast<const T *>(get(entity, info->id)) : nullptr;
    }
    /// @brief Typed form of remove(Entity, uint16_t).
    /// @param entity The entity to change.
    /// @return false when nothing was removed.
    template<class T> bool remove(Entity entity) {
      const auto *info = component_info<T>();
      return info && remove(entity, info->id);
    }

    /// @brief Call fn(Entity, C&...) for entities with all requested registered components.
    /// Iteration order is unspecified. Fields may be edited; structural operations
    /// on this World fail until all callbacks return. Do not retain references.
    /// A pool attached during iteration is left detached and makes valid() false;
    /// destroying the World or a pool during iteration terminates.
    /// @param fn Callback taking the entity and a reference to each requested component.
    template<class... C, class F> void each(F &&fn);

    /// @brief Start a walk over every entity that has a T, without a callback.
    ///
    /// `for(Entity e = world.first_with<T>(); e; e = world.next_with<T>(e))` visits each
    /// such entity once, in the pool's packed order. Fields may be edited during the walk;
    /// adding or removing T components, or destroying entities, can skip entities or end it early.
    /// @return The first entity with a T, or an invalid handle when there is none.
    template<class T> Entity first_with() const;

    /// @brief Continue a walk started by first_with<T>().
    /// @param previous The entity the walk visited last.
    /// @return The next entity with a T, or an invalid handle at the end of the walk.
    template<class T> Entity next_with(Entity previous) const;

  private:
    friend class ComponentPoolBase;
    friend struct SceneAccess;
    struct Slot { uint32_t generation = 1; uint16_t next = UINT16_MAX; bool alive = false; };
    const uint32_t id_;
    template<class T> const ComponentPool<T> *typed_pool() const;
    std::unique_ptr<Slot[]> slots_;
    uint16_t capacity_, count_ = 0, free_ = UINT16_MAX;
    ComponentPoolBase *pools_ = nullptr;
    ComponentPoolBase *registered_pools_[max_components] = {};
    bool querying_ = false;
    bool setup_failed_ = false;
    uint64_t structure_version_ = 1;
    ComponentPoolBase *pool_for(uint16_t component_id) const;
  };

  /// @brief Intrusive pool attachment: no allocation per attachment or entity removal.
  class ComponentPoolBase {
  public:
    ComponentPoolBase(const ComponentPoolBase &) = delete;
    ComponentPoolBase &operator=(const ComponentPoolBase &) = delete;

  private:
    /// @brief Attach to world, or stay detached and mark world invalid when the attachment is not allowed.
    ComponentPoolBase(World &world, const ComponentInfo *info, uint16_t capacity);
    virtual ~ComponentPoolBase();
    World *world_;
    friend class World;
    friend struct SceneAccess;
    template<class T> friend class ComponentPool;
    bool querying() const { return world_ && world_->querying_; }
    void bump_structure() noexcept { if(world_) ++world_->structure_version_; }
    virtual void *add_entity(uint16_t index) = 0;
    virtual const void *get_entity(uint16_t index) const = 0;
    virtual bool remove_entity(uint16_t index) noexcept = 0;
    virtual uint16_t size() const noexcept = 0;
    virtual uint16_t capacity() const noexcept = 0;
    virtual bool default_constructible() const noexcept = 0;
    uint16_t component_id_;
    ComponentPoolBase *next_;
  };

  /// @brief Packed typed storage with a sparse entity-to-slot lookup.
  /// Capacity is chosen at setup, separately from the World's entity budget.
  /// Structural changes invalidate pointers; no mutation during iteration.
  /// Attach after registration (e.g. in init()). Only one pool per registered
  /// type per World; unregistered types are available through the pool directly.
  template<class T> class ComponentPool final : public ComponentPoolBase {
    friend class World;
    static_assert(std::is_nothrow_move_constructible_v<T>, "packed components must move without throwing");
    static_assert(std::is_nothrow_destructible_v<T>, "component destructors must not throw");
    struct Storage { alignas(T) unsigned char bytes[sizeof(T)]; };
  public:
    /// @brief Attach typed storage to a World during setup.
    /// @param world Owner; attachments that are not allowed leave this pool detached with
    ///   capacity 0 and make world.valid() false.
    /// @param capacity Components this pool holds; at most world.capacity().
    ComponentPool(World &world, uint16_t capacity)
      : ComponentPoolBase(world, component_info<T>(), capacity), capacity_(world_ ? capacity : 0),
        data_(new Storage[capacity_]), entities_(new uint16_t[capacity_]),
        sparse_(new uint16_t[world.capacity()]) {
      for(uint16_t i = 0; i < world.capacity(); ++i) sparse_[i] = UINT16_MAX;
    }
    /// @brief Destroy the stored components and detach from the World. Terminates inside each().
    ~ComponentPool() override {
      if(querying()) std::terminate();
      clear();
    }

    /// @brief Construct this entity's component in place, or return the existing one unchanged.
    /// @param entity A live entity of the owning World.
    /// @param args Constructor arguments; construction must be noexcept.
    /// @return The component, or nullptr when detached, full, iterating or the entity is not live.
    template<class... Args> T *emplace(Entity entity, Args&&... args) {
      static_assert(std::is_nothrow_constructible_v<T, Args...>, "component construction must not throw during play");
      if(!world_ || querying() || !world_->alive(entity)) return nullptr;
      return emplace_index(entity.index(), std::forward<Args>(args)...);
    }
    /// @brief Find this entity's component.
    /// @param entity Any handle.
    /// @return The component, or nullptr when absent or the handle is not live.
    T *get(Entity entity) {
      return const_cast<T *>(std::as_const(*this).get(entity));
    }
    /// @brief Find this entity's component.
    /// @param entity Any handle.
    /// @return The component, or nullptr when absent or the handle is not live.
    const T *get(Entity entity) const {
      return world_ && world_->alive(entity) ? static_cast<const T *>(get_entity(entity.index())) : nullptr;
    }
    /// @brief Destroy this entity's component; the last component moves into its place.
    /// @param entity A live entity of the owning World.
    /// @return false when absent, detached, iterating or the handle is not live.
    bool erase(Entity entity) {
      return world_ && !querying() && world_->alive(entity) && remove_entity(entity.index());
    }
    /// @brief Count stored components.
    /// @return Components currently in the pool.
    uint16_t size() const noexcept override { return count_; }
    /// @brief The pool size fixed at construction.
    /// @return Most components the pool holds; 0 when the attachment failed.
    uint16_t capacity() const noexcept override { return capacity_; }

  private:
    bool default_constructible() const noexcept override { return std::is_nothrow_default_constructible_v<T>; }
    template<class... Args> T *emplace_index(uint16_t entity, Args&&... args) {
      const uint16_t existing = sparse_[entity];
      if(existing != UINT16_MAX) return at(existing);
      if(count_ == capacity_) return nullptr;
      T *value = ::new (static_cast<void *>(data_[count_].bytes)) T(std::forward<Args>(args)...);
      entities_[count_] = entity;
      sparse_[entity] = count_++;
      bump_structure();
      return value;
    }
    void *add_entity(uint16_t entity) override {
      if constexpr(std::is_nothrow_default_constructible_v<T>)
        return emplace_index(entity);
      else
        return const_cast<void *>(get_entity(entity));
    }
    const void *get_entity(uint16_t entity) const override {
      const uint16_t index = sparse_[entity];
      return index == UINT16_MAX ? nullptr : at(index);
    }
    T *at(uint16_t index) { return std::launder(reinterpret_cast<T *>(data_[index].bytes)); }
    const T *at(uint16_t index) const { return std::launder(reinterpret_cast<const T *>(data_[index].bytes)); }
    bool remove_entity(uint16_t entity) noexcept override {
      const uint16_t index = sparse_[entity];
      if(index == UINT16_MAX) return false;
      at(index)->~T();
      --count_;
      if(index != count_) {
        ::new (static_cast<void *>(data_[index].bytes)) T(std::move(*at(count_)));
        at(count_)->~T();
        entities_[index] = entities_[count_];
        sparse_[entities_[index]] = index;
      }
      sparse_[entity] = UINT16_MAX;
      bump_structure();
      return true;
    }
    void clear() noexcept { while(count_) at(--count_)->~T(); }
    uint16_t capacity_, count_ = 0;
    std::unique_ptr<Storage[]> data_;
    std::unique_ptr<uint16_t[]> entities_, sparse_;
  };

  template<class... C, class F> void World::each(F &&fn) {
    static_assert(sizeof...(C) > 0, "each requires at least one component type");
    auto attached = [this](const ComponentInfo *info) {
      return info ? pool_for(info->id) : nullptr;
    };
    auto pools = std::tuple{static_cast<ComponentPool<C> *>(attached(component_info<C>()))...};
    std::apply([&](auto *...pool) {
      if((!pool || ...)) return;

      const ComponentPoolBase *driver = nullptr;
      uint16_t count = UINT16_MAX;
      auto choose_driver = [&](const ComponentPoolBase *candidate, uint16_t size) {
        if(!driver || size < count) {
          driver = candidate;
          count = size;
        }
      };
      (choose_driver(pool, pool->size()), ...);
      if(!count) return;

      struct QueryScope {
        bool &active;
        bool previous;
        ~QueryScope() { active = previous; }
      };
      const QueryScope scope{querying_, std::exchange(querying_, true)};

      // Specialize the loop for the driver once, not once per entity. Its
      // component is already at the dense row; only the other pools need a lookup.
      auto visit = [&](auto *dense) {
        for(uint16_t row = 0; row < count; ++row) {
          const uint16_t index = dense->entities_[row];
          auto component_at = [&](auto *candidate) {
            if constexpr(std::is_same_v<decltype(candidate), decltype(dense)>) {
              return dense->at(row);
            } else {
              const uint16_t slot = candidate->sparse_[index];
              return slot == UINT16_MAX ? nullptr : candidate->at(slot);
            }
          };
          auto call_if_match = [&](auto *...value) {
            if((value && ...)) fn(Entity{slots_[index].generation, index, id_}, *value...);
          };
          call_if_match(component_at(pool)...);
        }
      };
      static_cast<void>(((driver == pool ? (visit(pool), true) : false) || ...));
    }, pools);
  }

  template<class T> const ComponentPool<T> *World::typed_pool() const {
    const auto *info = component_info<T>();
    return info ? static_cast<const ComponentPool<T> *>(pool_for(info->id)) : nullptr;
  }

  template<class T> Entity World::first_with() const {
    const auto *pool = typed_pool<T>();
    if(!pool || !pool->count_) return {};
    const uint16_t index = pool->entities_[0];
    return Entity{slots_[index].generation, index, id_};
  }

  template<class T> Entity World::next_with(Entity previous) const {
    const auto *pool = typed_pool<T>();
    if(!pool || !alive(previous)) return {};
    const uint16_t row = pool->sparse_[previous.index()];
    if(row == UINT16_MAX || row + 1 >= pool->count_) return {};
    const uint16_t index = pool->entities_[row + 1];
    return Entity{slots_[index].generation, index, id_};
  }
}
