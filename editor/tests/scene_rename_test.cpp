#include "../scene_rename.hpp"
#include "check.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
  namespace fs = std::filesystem;
  struct RenameLink { sdk::Entity target; };
  SDK_COMPONENT(RenameLink, target);
  struct RenameCaption { char text[sdk::string_field_size] = {}; };
  SDK_COMPONENT(RenameCaption, text);
  struct RenameAsset { char path[sdk::path_field_size] = {}; };
  SDK_COMPONENT(RenameAsset, path);

  // Each test gets its own project folder, and the rename's scene sources are read back from it.
  struct SceneRename : editor::test::TemporaryFolder {
    std::vector<std::string> paths;
    std::vector<sdk::ComponentInfo> types;
    std::map<std::string, std::string> loaded;

    SceneRename() : TemporaryFolder("blit-scene-rename") {
      for(uint16_t i = 0; i < sdk::component_count(); ++i) types.push_back(*sdk::component_by_id(i));
    }
    void file(const std::string &path, const std::string &text) {
      const auto absolute = root / fs::u8path(path);
      fs::create_directories(absolute.parent_path());
      std::ofstream output(absolute, std::ios::binary | std::ios::trunc);
      output.write(text.data(), static_cast<std::streamsize>(text.size()));
      CHECK(output.good());
      if(std::find(paths.begin(), paths.end(), path) == paths.end()) paths.push_back(path);
    }
    std::string bytes(const std::string &path) const {
      std::ifstream input(root / fs::u8path(path), std::ios::binary);
      return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    }
    std::vector<editor::SceneRenameFile> rename(const editor::SceneRenameTarget &target, std::string_view replacement) {
      return editor::prepare_scene_rename(root, paths, types.data(), static_cast<uint16_t>(types.size()), target, replacement);
    }
    static bool read(void *context, std::string_view path, std::string_view &text) {
      auto &fixture = *static_cast<SceneRename *>(context);
      auto &contents = fixture.loaded[std::string(path)];
      std::ifstream input(fixture.root / fs::u8path(path), std::ios::binary);
      if(!input) return false;
      contents.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
      text = contents;
      return true;
    }
    sdk::SceneReader reader() { return {this, read}; }
    void expect_no_transaction_files() const {
      for(const auto &entry : fs::recursive_directory_iterator(root))
        CHECK(entry.path().filename().u8string().find(".scene-rename-") == std::string::npos);
    }
  };
}

struct IncludedWorkshopPrefabUpdatesEveryCatalogueAndRuntimeInheritance : SceneRename { void run(); };
void IncludedWorkshopPrefabUpdatesEveryCatalogueAndRuntimeInheritance::run() {
  const std::string prefab =
    "scene 1 PavilionPrefabs\r\n# pavilion must stay in this comment\r\n"
    "prefab pavilion  # definition\r\n  Transform2D x=8 y=3\r\n"
    "  RenameAsset path=assets/mesh/pavilion.mesh.json\r\n";
  const std::string workshop =
    "scene 1 Workshop\ninclude scenes/prefabs.scene\n"
    "entity moving_pavilion : pavilion # inherited\n  Transform2D x=-1.5\n"
    "entity pavilion : pavilion name=display\n  RenameCaption text=pavilion\n";
  const std::string closeup =
    "scene 1 Closeup\ninclude scenes/prefabs.scene\nentity closeup : pavilion\n";
  const std::string independent =
    "scene 1 Unrelated\nprefab pavilion\n  Transform2D x=99\nentity unrelated : pavilion\n";
  file("scenes/prefabs.scene", prefab);
  file("scenes/workshop.scene", workshop);
  file("scenes/closeup.scene", closeup);
  file("scenes/independent.scene", independent);
  const auto changes = rename({"scenes/prefabs.scene", "pavilion", true}, "gazebo");
  CHECK(changes.size() == 3u);
  CHECK(bytes("scenes/prefabs.scene") == prefab);
  CHECK(bytes("scenes/workshop.scene") == workshop);
  editor::publish_scene_rename(root, changes);
  CHECK(bytes("scenes/prefabs.scene") == "scene 1 PavilionPrefabs\r\n# pavilion must stay in this comment\r\n"
    "prefab gazebo  # definition\r\n  Transform2D x=8 y=3\r\n"
    "  RenameAsset path=assets/mesh/pavilion.mesh.json\r\n");
  CHECK(bytes("scenes/workshop.scene") == "scene 1 Workshop\ninclude scenes/prefabs.scene\n"
    "entity moving_pavilion : gazebo # inherited\n  Transform2D x=-1.5\n"
    "entity pavilion : gazebo name=display\n  RenameCaption text=pavilion\n");
  CHECK(bytes("scenes/closeup.scene") == "scene 1 Closeup\ninclude scenes/prefabs.scene\nentity closeup : gazebo\n");
  CHECK(bytes("scenes/independent.scene") == independent);
  sdk::World world(8);
  sdk::ComponentPool<sdk::Name> names(world, 8);
  sdk::ComponentPool<sdk::Transform2D> transforms(world, 8);
  sdk::ComponentPool<RenameAsset> assets(world, 8);
  sdk::ComponentPool<RenameCaption> captions(world, 8);
  sdk::SceneRuntime runtime(world, {16, 32, 64, 4}, reader());
  sdk::SceneError error;
  CHECK(runtime.load("scenes/workshop.scene", error));
  CHECK(world.get<sdk::Transform2D>(world.find("moving_pavilion")) != nullptr);
  CHECK(world.get<sdk::Transform2D>(world.find("moving_pavilion"))->y == 3);
  CHECK(std::string_view(world.get<RenameAsset>(world.find("moving_pavilion"))->path) == "assets/mesh/pavilion.mesh.json");
  CHECK(runtime.load("scenes/closeup.scene", error));
  CHECK(world.get<sdk::Transform2D>(world.find("closeup"))->x == 8);
  CHECK(!(static_cast<bool>(runtime.spawn("pavilion", 0, 0, error))));
  CHECK(world.alive(runtime.spawn("gazebo", 1, 2, error)));
  editor::publish_scene_rename(root, changes, true);
  CHECK(bytes("scenes/prefabs.scene") == prefab);
  CHECK(bytes("scenes/workshop.scene") == workshop);
  CHECK(bytes("scenes/closeup.scene") == closeup);
  CHECK(runtime.load("scenes/workshop.scene", error));
  editor::publish_scene_rename(root, changes);
  CHECK(runtime.load("scenes/closeup.scene", error));
  expect_no_transaction_files();
}

struct EntityRenameUsesMetadataAndIncludeBindingsNotLiteralText : SceneRename { void run(); };
void EntityRenameUsesMetadataAndIncludeBindingsNotLiteralText::run() {
  const std::string root_text =
    "scene 1 Root\ninclude shared/peer.scene\nprefab hero\n"
    "entity hero : hero # @hero hero\n  RenameLink target=\"@he\\162o\"\n"
    "  RenameCaption text=\"@hero\"\n  RenameAsset path=assets/hero.cpp\n";
  const std::string peer =
    "scene 1 Peer\nentity peer name=custom\n\tRenameLink target = @hero # @hero\n";
  const std::string unrelated =
    "scene 1 Unrelated\nentity hero\n  RenameLink target=@hero\n";
  file("root.scene", root_text);
  // This source is only valid in its parent's catalogue.
  file("shared/peer.scene", peer);
  file("unrelated.scene", unrelated);
  const auto changes = rename({"root.scene", "hero", false}, "player");
  CHECK(changes.size() == 2u);
  editor::publish_scene_rename(root, changes);
  CHECK(bytes("root.scene") == "scene 1 Root\ninclude shared/peer.scene\nprefab hero\n"
    "entity player : hero # @hero hero\n  RenameLink target=\"@player\"\n"
    "  RenameCaption text=\"@hero\"\n  RenameAsset path=assets/hero.cpp\n");
  CHECK(bytes("shared/peer.scene") == "scene 1 Peer\nentity peer name=custom\n\tRenameLink target = @player # @hero\n");
  CHECK(bytes("unrelated.scene") == unrelated);
  sdk::World world(4);
  sdk::ComponentPool<sdk::Name> names(world, 4);
  sdk::ComponentPool<RenameLink> links(world, 4);
  sdk::ComponentPool<RenameCaption> captions(world, 4);
  sdk::ComponentPool<RenameAsset> assets(world, 4);
  sdk::SceneRuntime runtime(world, {8, 16, 32, 3}, reader());
  sdk::SceneError error;
  CHECK(runtime.load("root.scene", error));
  const auto player = world.find("player");
  CHECK(!(world.alive(world.find("hero"))));
  CHECK(world.alive(player));
  CHECK(world.get<RenameLink>(player)->target.index() == player.index());
  CHECK(world.get<RenameLink>(player)->target.generation() == player.generation());
  CHECK(world.get<RenameLink>(world.find("custom"))->target.index() == player.index());
  CHECK(world.get<RenameLink>(world.find("custom"))->target.generation() == player.generation());
  CHECK(std::string_view(world.get<RenameCaption>(player)->text) == "@hero");
  editor::publish_scene_rename(root, changes, true);
  CHECK(bytes("root.scene") == root_text);
  CHECK(bytes("shared/peer.scene") == peer);
  CHECK(runtime.load("root.scene", error));
  CHECK(world.alive(world.find("hero")));
}

struct ExplicitDefaultNameChangesButCustomDisplayNameDoesNot : SceneRename { void run(); };
void ExplicitDefaultNameChangesButCustomDisplayNameDoesNot::run() {
  file("default.scene", "scene 1 Default\nentity hero name=\"he\\162o\"\n");
  auto changes = rename({"default.scene", "hero", false}, "player");
  editor::publish_scene_rename(root, changes);
  CHECK(bytes("default.scene") == "scene 1 Default\nentity player name=\"player\"\n");
  file("custom.scene", "scene 1 Custom\nentity hero name=\"The Hero\"\n");
  changes = rename({"custom.scene", "hero", false}, "player");
  editor::publish_scene_rename(root, changes);
  CHECK(bytes("custom.scene") == "scene 1 Custom\nentity player name=\"The Hero\"\n");
}

struct CollisionsInvalidNamesAndUnresolvedConsumersNeverMutateSources : SceneRename { void run(); };
void CollisionsInvalidNamesAndUnresolvedConsumersNeverMutateSources::run() {
  const std::string source = "scene 1 Root\nentity hero\nentity occupied\nentity custom name=display\n";
  file("root.scene", source);
  for(const auto &replacement : {std::string("occupied"), std::string("display"), std::string(),
      std::string("bad name"), std::string("bad:key"), std::string("bad#key"), std::string(64, 'a'),
      std::string(sdk::string_field_size, 'a')}) {
    CHECK(editor::test::throws<std::runtime_error>([&] { rename({"root.scene", "hero", false}, replacement); }));
    CHECK(bytes("root.scene") == source);
  }
  CHECK(rename({"root.scene", "hero", false}, "hero").empty());
  CHECK(editor::test::throws<std::runtime_error>([&] { rename({"root.scene", "missing", false}, "other"); }));
  file("broken.scene", "scene 1 Broken\ninclude missing.scene\n");
  CHECK(editor::test::throws<std::runtime_error>([&] { rename({"root.scene", "hero", false}, "other"); }));
  CHECK(bytes("root.scene") == source);
  expect_no_transaction_files();
}

struct IncludedPrefabCollisionInClosedConsumerIsRejected : SceneRename { void run(); };
void IncludedPrefabCollisionInClosedConsumerIsRejected::run() {
  const std::string prefab = "scene 1 Prefabs\nprefab pavilion\n";
  file("prefabs.scene", prefab);
  file("closed.scene", "scene 1 Closed\ninclude prefabs.scene\nprefab gazebo\nentity prop : pavilion\n");
  CHECK(editor::test::throws<std::runtime_error>([&] { rename({"prefabs.scene", "pavilion", true}, "gazebo"); }));
  CHECK(bytes("prefabs.scene") == prefab);
  CHECK(bytes("closed.scene") == "scene 1 Closed\ninclude prefabs.scene\nprefab gazebo\nentity prop : pavilion\n");
}

struct SharedReferenceWithDifferentEntityBindingsIsActionablyRejected : SceneRename { void run(); };
void SharedReferenceWithDifferentEntityBindingsIsActionablyRejected::run() {
  file("first.scene", "scene 1 First\ninclude peer.scene\nentity hero\n");
  file("second.scene", "scene 1 Second\ninclude peer.scene\nentity hero\n");
  file("peer.scene", "scene 1 Peer\nentity peer\n  RenameLink target=@hero\n");
  try {
    rename({"first.scene", "hero", false}, "player");
    editor::test::fail(__FILE__, __LINE__, "shared reference cannot be changed for just one catalogue");
  } catch(const std::runtime_error &error) {
    CHECK(std::string(error.what()).find("Ambiguous scene reference in peer.scene") != std::string::npos);
  }
  CHECK(bytes("peer.scene") == "scene 1 Peer\nentity peer\n  RenameLink target=@hero\n");
  CHECK(bytes("first.scene") == "scene 1 First\ninclude peer.scene\nentity hero\n");
}

struct SharedInheritanceWithDifferentPrefabBindingsIsRejected : SceneRename { void run(); };
void SharedInheritanceWithDifferentPrefabBindingsIsRejected::run() {
  file("first.scene", "scene 1 First\ninclude shared.scene\nprefab pavilion\n");
  file("second.scene", "scene 1 Second\ninclude shared.scene\nprefab pavilion\n");
  file("shared.scene", "scene 1 Shared\nentity prop : pavilion\n");
  CHECK(editor::test::throws<std::runtime_error>([&] { rename({"first.scene", "pavilion", true}, "gazebo"); }));
  CHECK(bytes("shared.scene") == "scene 1 Shared\nentity prop : pavilion\n");
}

struct NestedIncludedEntityDefinitionAndAllConsumersChangeBySourceIdentity : SceneRename { void run(); };
void NestedIncludedEntityDefinitionAndAllConsumersChangeBySourceIdentity::run() {
  const std::string shared = "scene 1 Shared\nentity hero\n  RenameLink target=@hero\n";
  file("catalogue/shared.scene", shared);
  file("catalogue/bridge.scene", "scene 1 Bridge\ninclude catalogue/shared.scene\n");
  file("first.scene", "scene 1 First\ninclude catalogue/bridge.scene\nentity first\n  RenameLink target=@hero\n");
  file("second.scene", "scene 1 Second\ninclude catalogue/shared.scene\nentity second name=custom\n  RenameLink target=@hero\n");
  file("independent.scene", "scene 1 Independent\nentity hero\n  RenameLink target=@hero\n");
  // Only saved project roots need to be supplied; include discovery is recursive.
  paths = {"first.scene", "second.scene", "independent.scene"};
  const auto changes = rename({"catalogue/shared.scene", "hero", false}, "player");
  CHECK(changes.size() == 3u);
  editor::publish_scene_rename(root, changes);
  CHECK(bytes("catalogue/shared.scene") == "scene 1 Shared\nentity player\n  RenameLink target=@player\n");
  CHECK(bytes("catalogue/bridge.scene") == "scene 1 Bridge\ninclude catalogue/shared.scene\n");
  CHECK(bytes("first.scene") == "scene 1 First\ninclude catalogue/bridge.scene\nentity first\n  RenameLink target=@player\n");
  CHECK(bytes("second.scene") == "scene 1 Second\ninclude catalogue/shared.scene\nentity second name=custom\n  RenameLink target=@player\n");
  CHECK(bytes("independent.scene") == "scene 1 Independent\nentity hero\n  RenameLink target=@hero\n");
  sdk::World world(4);
  sdk::ComponentPool<sdk::Name> names(world, 4);
  sdk::ComponentPool<RenameLink> links(world, 4);
  sdk::SceneRuntime runtime(world, {8, 16, 32, 4}, reader());
  sdk::SceneError error;
  CHECK(runtime.load("first.scene", error));
  const auto player = world.find("player");
  CHECK(world.alive(player));
  CHECK(world.get<RenameLink>(world.find("first"))->target.index() == player.index());
  CHECK(runtime.load("second.scene", error));
  CHECK(world.get<RenameLink>(world.find("custom"))->target.index() == world.find("player").index());
  editor::publish_scene_rename(root, changes, true);
  CHECK(bytes("catalogue/shared.scene") == shared);
  expect_no_transaction_files();
}

struct ExternalMetadataDeterminesReferenceTypeRatherThanRegistryNames : SceneRename { void run(); };
void ExternalMetadataDeterminesReferenceTypeRatherThanRegistryNames::run() {
  const sdk::FieldInfo fields[] = {{"ref", sdk::FieldType::Entity, 0}, {"text", sdk::FieldType::String, 0}};
  const sdk::ComponentInfo metadata[] = {{"ProjectLink", 0, 0, fields, 2}};
  file("root.scene", "scene 1 Root\nentity hero\n  ProjectLink text=@hero ref=@hero\n");
  const auto changes = editor::prepare_scene_rename(root, paths, metadata, 1, {"root.scene", "hero", false}, "player");
  editor::publish_scene_rename(root, changes);
  CHECK(bytes("root.scene") == "scene 1 Root\nentity player\n  ProjectLink text=@hero ref=@player\n");
}

struct HistoryValidationRestoresEscapingAndCustomNameEqualRenamedKey : SceneRename { void run(); };
void HistoryValidationRestoresEscapingAndCustomNameEqualRenamedKey::run() {
  const std::string long_key(30, 'a');
  const std::string original = "scene 1 Root\nentity " + long_key + " name=foo\n"
    "entity peer\n  RenameLink target=\"@\\141" + std::string(29, 'a') + "\"\n";
  file("root.scene", original);
  const auto changes = rename({"root.scene", long_key, false}, "foo");
  editor::publish_scene_rename(root, changes);
  // Inverse prepare would mistake the preserved custom Name foo for a default
  // and reject the old long key. Exact staged-byte validation must not do that.
  editor::validate_scene_rename(root, paths, types.data(), static_cast<uint16_t>(types.size()), changes, true);
  editor::publish_scene_rename(root, changes, true);
  CHECK(bytes("root.scene") == original);
  editor::validate_scene_rename(root, paths, types.data(), static_cast<uint16_t>(types.size()), changes);
  editor::publish_scene_rename(root, changes);
  CHECK(bytes("root.scene") == "scene 1 Root\nentity foo name=foo\nentity peer\n  RenameLink target=\"@foo\"\n");
}

struct HistoryValidationChecksNewClosedConsumersBeforeUndoAndRedo : SceneRename { void run(); };
void HistoryValidationChecksNewClosedConsumersBeforeUndoAndRedo::run() {
  file("prefabs.scene", "scene 1 Prefabs\nprefab pavilion\n");
  file("root.scene", "scene 1 Root\ninclude prefabs.scene\nentity prop : pavilion\n");
  const auto changes = rename({"prefabs.scene", "pavilion", true}, "gazebo");
  editor::publish_scene_rename(root, changes);
  file("new.scene", "scene 1 New\ninclude prefabs.scene\nentity extra : gazebo\n");
  CHECK(editor::test::throws<std::runtime_error>([&] { editor::validate_scene_rename(root, paths, types.data(), static_cast<uint16_t>(types.size()), changes, true); }));
  CHECK(bytes("prefabs.scene") == "scene 1 Prefabs\nprefab gazebo\n");
  file("new.scene", "scene 1 New\ninclude prefabs.scene\n");
  editor::validate_scene_rename(root, paths, types.data(), static_cast<uint16_t>(types.size()), changes, true);
  editor::publish_scene_rename(root, changes, true);
  file("new.scene", "scene 1 New\ninclude prefabs.scene\nentity extra : pavilion\n");
  CHECK(editor::test::throws<std::runtime_error>([&] { editor::validate_scene_rename(root, paths, types.data(), static_cast<uint16_t>(types.size()), changes); }));
  CHECK(bytes("prefabs.scene") == "scene 1 Prefabs\nprefab pavilion\n");
  expect_no_transaction_files();
}

struct LongKeysRequireCustomNameAndPrefabAndEntityNamespacesStaySeparate : SceneRename { void run(); };
void LongKeysRequireCustomNameAndPrefabAndEntityNamespacesStaySeparate::run() {
  file("root.scene", "scene 1 Root\nprefab hero\nentity hero : hero name=custom\n");
  const std::string long_key(63, 'a');
  auto changes = rename({"root.scene", "hero", false}, long_key);
  editor::publish_scene_rename(root, changes);
  CHECK(bytes("root.scene") == "scene 1 Root\nprefab hero\nentity " + long_key + " : hero name=custom\n");
  changes = rename({"root.scene", "hero", true}, long_key);
  editor::publish_scene_rename(root, changes);
  CHECK(bytes("root.scene") == "scene 1 Root\nprefab " + long_key + "\nentity " + long_key + " : " + long_key + " name=custom\n");
}

struct PublishPreflightsAllFilesAndUndoPreservesExternalEdits : SceneRename { void run(); };
void PublishPreflightsAllFilesAndUndoPreservesExternalEdits::run() {
  file("prefabs.scene", "scene 1 Prefabs\nprefab pavilion\n");
  file("root.scene", "scene 1 Root\ninclude prefabs.scene\nentity prop : pavilion\n");
  const auto changes = rename({"prefabs.scene", "pavilion", true}, "gazebo");
  file("root.scene", bytes("root.scene") + "# external\n");
  CHECK(editor::test::throws<std::runtime_error>([&] { editor::publish_scene_rename(root, changes); }));
  CHECK(bytes("prefabs.scene") == "scene 1 Prefabs\nprefab pavilion\n");
  CHECK(bytes("root.scene") == "scene 1 Root\ninclude prefabs.scene\nentity prop : pavilion\n# external\n");
  file("root.scene", "scene 1 Root\ninclude prefabs.scene\nentity prop : pavilion\n");
  editor::publish_scene_rename(root, changes);
  file("root.scene", bytes("root.scene") + "# newer external\n");
  CHECK(editor::test::throws<std::runtime_error>([&] { editor::publish_scene_rename(root, changes, true); }));
  CHECK(bytes("prefabs.scene") == "scene 1 Prefabs\nprefab gazebo\n");
  CHECK(bytes("root.scene") == "scene 1 Root\ninclude prefabs.scene\nentity prop : gazebo\n# newer external\n");
  expect_no_transaction_files();
}

#ifdef _WIN32
struct MidPublicationFailureRestoresPreviouslyPublishedFiles : SceneRename { void run(); };
void MidPublicationFailureRestoresPreviouslyPublishedFiles::run() {
  const std::string prefab = "scene 1 Prefabs\nprefab pavilion\n";
  const std::string consumer = "scene 1 Root\ninclude a-prefabs.scene\nentity prop : pavilion\n";
  file("a-prefabs.scene", prefab);
  file("z-root.scene", consumer);
  const auto changes = rename({"a-prefabs.scene", "pavilion", true}, "gazebo");
  CHECK(changes.size() == 2u);
  CHECK(changes.front().path == "a-prefabs.scene");
  // Permit all reads/writes but deny delete-sharing: preflight and staging work,
  // then Windows rejects renaming the second original after the first publishes.
  const HANDLE lock = CreateFileW((root / "z-root.scene").c_str(), GENERIC_READ,
    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  CHECK(lock != INVALID_HANDLE_VALUE);
  CHECK(editor::test::throws<std::runtime_error>([&] { editor::publish_scene_rename(root, changes); }));
  CloseHandle(lock);
  CHECK(bytes("a-prefabs.scene") == prefab);
  CHECK(bytes("z-root.scene") == consumer);
  expect_no_transaction_files();
}
#endif

int main() {
  IncludedWorkshopPrefabUpdatesEveryCatalogueAndRuntimeInheritance().run();
  EntityRenameUsesMetadataAndIncludeBindingsNotLiteralText().run();
  ExplicitDefaultNameChangesButCustomDisplayNameDoesNot().run();
  CollisionsInvalidNamesAndUnresolvedConsumersNeverMutateSources().run();
  IncludedPrefabCollisionInClosedConsumerIsRejected().run();
  SharedReferenceWithDifferentEntityBindingsIsActionablyRejected().run();
  SharedInheritanceWithDifferentPrefabBindingsIsRejected().run();
  NestedIncludedEntityDefinitionAndAllConsumersChangeBySourceIdentity().run();
  ExternalMetadataDeterminesReferenceTypeRatherThanRegistryNames().run();
  HistoryValidationRestoresEscapingAndCustomNameEqualRenamedKey().run();
  HistoryValidationChecksNewClosedConsumersBeforeUndoAndRedo().run();
  LongKeysRequireCustomNameAndPrefabAndEntityNamespacesStaySeparate().run();
  PublishPreflightsAllFilesAndUndoPreservesExternalEdits().run();
#ifdef _WIN32
  MidPublicationFailureRestoresPreviouslyPublishedFiles().run();
#endif
  std::puts("Scene rename tests passed");
  return EXIT_SUCCESS;
}
