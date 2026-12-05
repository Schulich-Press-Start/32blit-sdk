#include <gtest/gtest.h>
#include "../scene_rename.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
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

  class SceneRename : public testing::Test {
  protected:
    fs::path root;
    std::vector<std::string> paths;
    std::vector<sdk::ComponentInfo> types;
    std::map<std::string, std::string> loaded;

    void SetUp() override {
      static std::atomic<unsigned> next{0};
      root = fs::canonical(fs::temp_directory_path()) /
        ("blit-scene-rename-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + '-' + std::to_string(++next));
      fs::create_directory(root);
      for(uint16_t i = 0; i < sdk::component_count(); ++i) types.push_back(*sdk::component_by_id(i));
    }
    void TearDown() override {
      std::error_code error;
      fs::remove_all(root, error);
    }
    void file(const std::string &path, const std::string &text) {
      const auto absolute = root / fs::u8path(path);
      fs::create_directories(absolute.parent_path());
      std::ofstream output(absolute, std::ios::binary | std::ios::trunc);
      output.write(text.data(), static_cast<std::streamsize>(text.size()));
      ASSERT_TRUE(output.good());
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
        EXPECT_EQ(entry.path().filename().u8string().find(".scene-rename-"), std::string::npos);
    }
  };
}

TEST_F(SceneRename, IncludedWorkshopPrefabUpdatesEveryCatalogueAndRuntimeInheritance) {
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
  ASSERT_EQ(changes.size(), 3u);
  EXPECT_EQ(bytes("scenes/prefabs.scene"), prefab);
  EXPECT_EQ(bytes("scenes/workshop.scene"), workshop);
  editor::publish_scene_rename(root, changes);
  EXPECT_EQ(bytes("scenes/prefabs.scene"),
    "scene 1 PavilionPrefabs\r\n# pavilion must stay in this comment\r\n"
    "prefab gazebo  # definition\r\n  Transform2D x=8 y=3\r\n"
    "  RenameAsset path=assets/mesh/pavilion.mesh.json\r\n");
  EXPECT_EQ(bytes("scenes/workshop.scene"),
    "scene 1 Workshop\ninclude scenes/prefabs.scene\n"
    "entity moving_pavilion : gazebo # inherited\n  Transform2D x=-1.5\n"
    "entity pavilion : gazebo name=display\n  RenameCaption text=pavilion\n");
  EXPECT_EQ(bytes("scenes/closeup.scene"),
    "scene 1 Closeup\ninclude scenes/prefabs.scene\nentity closeup : gazebo\n");
  EXPECT_EQ(bytes("scenes/independent.scene"), independent);
  sdk::World world(8);
  sdk::ComponentPool<sdk::Name> names(world, 8);
  sdk::ComponentPool<sdk::Transform2D> transforms(world, 8);
  sdk::ComponentPool<RenameAsset> assets(world, 8);
  sdk::ComponentPool<RenameCaption> captions(world, 8);
  sdk::SceneRuntime runtime(world, {16, 32, 64, 4}, reader());
  sdk::SceneError error;
  ASSERT_TRUE(runtime.load("scenes/workshop.scene", error)) << error.message;
  ASSERT_NE(world.get<sdk::Transform2D>(world.find("moving_pavilion")), nullptr);
  EXPECT_FLOAT_EQ(world.get<sdk::Transform2D>(world.find("moving_pavilion"))->y, 3);
  EXPECT_STREQ(world.get<RenameAsset>(world.find("moving_pavilion"))->path, "assets/mesh/pavilion.mesh.json");
  ASSERT_TRUE(runtime.load("scenes/closeup.scene", error)) << error.message;
  EXPECT_FLOAT_EQ(world.get<sdk::Transform2D>(world.find("closeup"))->x, 8);
  EXPECT_FALSE(static_cast<bool>(runtime.spawn("pavilion", 0, 0, error)));
  EXPECT_TRUE(world.alive(runtime.spawn("gazebo", 1, 2, error)));
  editor::publish_scene_rename(root, changes, true);
  EXPECT_EQ(bytes("scenes/prefabs.scene"), prefab);
  EXPECT_EQ(bytes("scenes/workshop.scene"), workshop);
  EXPECT_EQ(bytes("scenes/closeup.scene"), closeup);
  ASSERT_TRUE(runtime.load("scenes/workshop.scene", error)) << error.message;
  editor::publish_scene_rename(root, changes);
  ASSERT_TRUE(runtime.load("scenes/closeup.scene", error)) << error.message;
  expect_no_transaction_files();
}

TEST_F(SceneRename, EntityRenameUsesMetadataAndIncludeBindingsNotLiteralText) {
  const std::string root_text =
    "scene 1 Root\ninclude shared/peer.scene\nprefab hero\n"
    "entity hero : hero # @hero hero\n  RenameLink target=\"@he\\162o\"\n"
    "  RenameCaption text=\"@hero\"\n  RenameAsset path=assets/hero.cpp\n";
  const std::string peer =
    "scene 1 Peer\nentity peer name=custom\n\tRenameLink target = @hero # @hero\n";
  const std::string unrelated =
    "scene 1 Unrelated\nentity hero\n  RenameLink target=@hero\n";
  file("root.scene", root_text);
  file("shared/peer.scene", peer); // This source is only valid in its parent's catalogue.
  file("unrelated.scene", unrelated);
  const auto changes = rename({"root.scene", "hero", false}, "player");
  ASSERT_EQ(changes.size(), 2u);
  editor::publish_scene_rename(root, changes);
  EXPECT_EQ(bytes("root.scene"),
    "scene 1 Root\ninclude shared/peer.scene\nprefab hero\n"
    "entity player : hero # @hero hero\n  RenameLink target=\"@player\"\n"
    "  RenameCaption text=\"@hero\"\n  RenameAsset path=assets/hero.cpp\n");
  EXPECT_EQ(bytes("shared/peer.scene"),
    "scene 1 Peer\nentity peer name=custom\n\tRenameLink target = @player # @hero\n");
  EXPECT_EQ(bytes("unrelated.scene"), unrelated);
  sdk::World world(4);
  sdk::ComponentPool<sdk::Name> names(world, 4);
  sdk::ComponentPool<RenameLink> links(world, 4);
  sdk::ComponentPool<RenameCaption> captions(world, 4);
  sdk::ComponentPool<RenameAsset> assets(world, 4);
  sdk::SceneRuntime runtime(world, {8, 16, 32, 3}, reader());
  sdk::SceneError error;
  ASSERT_TRUE(runtime.load("root.scene", error)) << error.message;
  const auto player = world.find("player");
  EXPECT_FALSE(world.alive(world.find("hero")));
  EXPECT_TRUE(world.alive(player));
  EXPECT_EQ(world.get<RenameLink>(player)->target.index(), player.index());
  EXPECT_EQ(world.get<RenameLink>(player)->target.generation(), player.generation());
  EXPECT_EQ(world.get<RenameLink>(world.find("custom"))->target.index(), player.index());
  EXPECT_EQ(world.get<RenameLink>(world.find("custom"))->target.generation(), player.generation());
  EXPECT_STREQ(world.get<RenameCaption>(player)->text, "@hero");
  editor::publish_scene_rename(root, changes, true);
  EXPECT_EQ(bytes("root.scene"), root_text);
  EXPECT_EQ(bytes("shared/peer.scene"), peer);
  ASSERT_TRUE(runtime.load("root.scene", error)) << error.message;
  EXPECT_TRUE(world.alive(world.find("hero")));
}

TEST_F(SceneRename, ExplicitDefaultNameChangesButCustomDisplayNameDoesNot) {
  file("default.scene", "scene 1 Default\nentity hero name=\"he\\162o\"\n");
  auto changes = rename({"default.scene", "hero", false}, "player");
  editor::publish_scene_rename(root, changes);
  EXPECT_EQ(bytes("default.scene"), "scene 1 Default\nentity player name=\"player\"\n");
  file("custom.scene", "scene 1 Custom\nentity hero name=\"The Hero\"\n");
  changes = rename({"custom.scene", "hero", false}, "player");
  editor::publish_scene_rename(root, changes);
  EXPECT_EQ(bytes("custom.scene"), "scene 1 Custom\nentity player name=\"The Hero\"\n");
}

TEST_F(SceneRename, CollisionsInvalidNamesAndUnresolvedConsumersNeverMutateSources) {
  const std::string source = "scene 1 Root\nentity hero\nentity occupied\nentity custom name=display\n";
  file("root.scene", source);
  for(const auto &replacement : {std::string("occupied"), std::string("display"), std::string(),
      std::string("bad name"), std::string("bad:key"), std::string("bad#key"), std::string(64, 'a'),
      std::string(sdk::string_field_size, 'a')}) {
    EXPECT_THROW(rename({"root.scene", "hero", false}, replacement), std::runtime_error) << replacement;
    EXPECT_EQ(bytes("root.scene"), source);
  }
  EXPECT_TRUE(rename({"root.scene", "hero", false}, "hero").empty());
  EXPECT_THROW(rename({"root.scene", "missing", false}, "other"), std::runtime_error);
  file("broken.scene", "scene 1 Broken\ninclude missing.scene\n");
  EXPECT_THROW(rename({"root.scene", "hero", false}, "other"), std::runtime_error);
  EXPECT_EQ(bytes("root.scene"), source);
  expect_no_transaction_files();
}

TEST_F(SceneRename, IncludedPrefabCollisionInClosedConsumerIsRejected) {
  const std::string prefab = "scene 1 Prefabs\nprefab pavilion\n";
  file("prefabs.scene", prefab);
  file("closed.scene", "scene 1 Closed\ninclude prefabs.scene\nprefab gazebo\nentity prop : pavilion\n");
  EXPECT_THROW(rename({"prefabs.scene", "pavilion", true}, "gazebo"), std::runtime_error);
  EXPECT_EQ(bytes("prefabs.scene"), prefab);
  EXPECT_EQ(bytes("closed.scene"), "scene 1 Closed\ninclude prefabs.scene\nprefab gazebo\nentity prop : pavilion\n");
}

TEST_F(SceneRename, SharedReferenceWithDifferentEntityBindingsIsActionablyRejected) {
  file("first.scene", "scene 1 First\ninclude peer.scene\nentity hero\n");
  file("second.scene", "scene 1 Second\ninclude peer.scene\nentity hero\n");
  file("peer.scene", "scene 1 Peer\nentity peer\n  RenameLink target=@hero\n");
  try {
    rename({"first.scene", "hero", false}, "player");
    FAIL() << "Shared reference cannot be changed for just one catalogue";
  } catch(const std::runtime_error &error) {
    EXPECT_NE(std::string(error.what()).find("Ambiguous scene reference in peer.scene"), std::string::npos);
  }
  EXPECT_EQ(bytes("peer.scene"), "scene 1 Peer\nentity peer\n  RenameLink target=@hero\n");
  EXPECT_EQ(bytes("first.scene"), "scene 1 First\ninclude peer.scene\nentity hero\n");
}

TEST_F(SceneRename, SharedInheritanceWithDifferentPrefabBindingsIsRejected) {
  file("first.scene", "scene 1 First\ninclude shared.scene\nprefab pavilion\n");
  file("second.scene", "scene 1 Second\ninclude shared.scene\nprefab pavilion\n");
  file("shared.scene", "scene 1 Shared\nentity prop : pavilion\n");
  EXPECT_THROW(rename({"first.scene", "pavilion", true}, "gazebo"), std::runtime_error);
  EXPECT_EQ(bytes("shared.scene"), "scene 1 Shared\nentity prop : pavilion\n");
}

TEST_F(SceneRename, NestedIncludedEntityDefinitionAndAllConsumersChangeBySourceIdentity) {
  const std::string shared = "scene 1 Shared\nentity hero\n  RenameLink target=@hero\n";
  file("catalogue/shared.scene", shared);
  file("catalogue/bridge.scene", "scene 1 Bridge\ninclude catalogue/shared.scene\n");
  file("first.scene", "scene 1 First\ninclude catalogue/bridge.scene\nentity first\n  RenameLink target=@hero\n");
  file("second.scene", "scene 1 Second\ninclude catalogue/shared.scene\nentity second name=custom\n  RenameLink target=@hero\n");
  file("independent.scene", "scene 1 Independent\nentity hero\n  RenameLink target=@hero\n");
  // Only saved project roots need to be supplied; include discovery is recursive.
  paths = {"first.scene", "second.scene", "independent.scene"};
  const auto changes = rename({"catalogue/shared.scene", "hero", false}, "player");
  ASSERT_EQ(changes.size(), 3u);
  editor::publish_scene_rename(root, changes);
  EXPECT_EQ(bytes("catalogue/shared.scene"), "scene 1 Shared\nentity player\n  RenameLink target=@player\n");
  EXPECT_EQ(bytes("catalogue/bridge.scene"), "scene 1 Bridge\ninclude catalogue/shared.scene\n");
  EXPECT_EQ(bytes("first.scene"), "scene 1 First\ninclude catalogue/bridge.scene\nentity first\n  RenameLink target=@player\n");
  EXPECT_EQ(bytes("second.scene"), "scene 1 Second\ninclude catalogue/shared.scene\nentity second name=custom\n  RenameLink target=@player\n");
  EXPECT_EQ(bytes("independent.scene"), "scene 1 Independent\nentity hero\n  RenameLink target=@hero\n");
  sdk::World world(4);
  sdk::ComponentPool<sdk::Name> names(world, 4);
  sdk::ComponentPool<RenameLink> links(world, 4);
  sdk::SceneRuntime runtime(world, {8, 16, 32, 4}, reader());
  sdk::SceneError error;
  ASSERT_TRUE(runtime.load("first.scene", error)) << error.message;
  const auto player = world.find("player");
  EXPECT_TRUE(world.alive(player));
  EXPECT_EQ(world.get<RenameLink>(world.find("first"))->target.index(), player.index());
  ASSERT_TRUE(runtime.load("second.scene", error)) << error.message;
  EXPECT_EQ(world.get<RenameLink>(world.find("custom"))->target.index(), world.find("player").index());
  editor::publish_scene_rename(root, changes, true);
  EXPECT_EQ(bytes("catalogue/shared.scene"), shared);
  expect_no_transaction_files();
}

TEST_F(SceneRename, ExternalMetadataDeterminesReferenceTypeRatherThanRegistryNames) {
  const sdk::FieldInfo fields[] = {{"ref", sdk::FieldType::Entity, 0}, {"text", sdk::FieldType::String, 0}};
  const sdk::ComponentInfo metadata[] = {{"ProjectLink", 0, 0, fields, 2}};
  file("root.scene", "scene 1 Root\nentity hero\n  ProjectLink text=@hero ref=@hero\n");
  const auto changes = editor::prepare_scene_rename(root, paths, metadata, 1, {"root.scene", "hero", false}, "player");
  editor::publish_scene_rename(root, changes);
  EXPECT_EQ(bytes("root.scene"), "scene 1 Root\nentity player\n  ProjectLink text=@hero ref=@player\n");
}

TEST_F(SceneRename, HistoryValidationRestoresEscapingAndCustomNameEqualRenamedKey) {
  const std::string long_key(30, 'a');
  const std::string original = "scene 1 Root\nentity " + long_key + " name=foo\n"
    "entity peer\n  RenameLink target=\"@\\141" + std::string(29, 'a') + "\"\n";
  file("root.scene", original);
  const auto changes = rename({"root.scene", long_key, false}, "foo");
  editor::publish_scene_rename(root, changes);
  // Inverse prepare would mistake the preserved custom Name foo for a default
  // and reject the old long key. Exact staged-byte validation must not do that.
  EXPECT_NO_THROW(editor::validate_scene_rename(root, paths, types.data(), static_cast<uint16_t>(types.size()), changes, true));
  editor::publish_scene_rename(root, changes, true);
  EXPECT_EQ(bytes("root.scene"), original);
  EXPECT_NO_THROW(editor::validate_scene_rename(root, paths, types.data(), static_cast<uint16_t>(types.size()), changes));
  editor::publish_scene_rename(root, changes);
  EXPECT_EQ(bytes("root.scene"), "scene 1 Root\nentity foo name=foo\nentity peer\n  RenameLink target=\"@foo\"\n");
}

TEST_F(SceneRename, HistoryValidationChecksNewClosedConsumersBeforeUndoAndRedo) {
  file("prefabs.scene", "scene 1 Prefabs\nprefab pavilion\n");
  file("root.scene", "scene 1 Root\ninclude prefabs.scene\nentity prop : pavilion\n");
  const auto changes = rename({"prefabs.scene", "pavilion", true}, "gazebo");
  editor::publish_scene_rename(root, changes);
  file("new.scene", "scene 1 New\ninclude prefabs.scene\nentity extra : gazebo\n");
  EXPECT_THROW(editor::validate_scene_rename(root, paths, types.data(), static_cast<uint16_t>(types.size()), changes, true), std::runtime_error);
  EXPECT_EQ(bytes("prefabs.scene"), "scene 1 Prefabs\nprefab gazebo\n");
  file("new.scene", "scene 1 New\ninclude prefabs.scene\n");
  EXPECT_NO_THROW(editor::validate_scene_rename(root, paths, types.data(), static_cast<uint16_t>(types.size()), changes, true));
  editor::publish_scene_rename(root, changes, true);
  file("new.scene", "scene 1 New\ninclude prefabs.scene\nentity extra : pavilion\n");
  EXPECT_THROW(editor::validate_scene_rename(root, paths, types.data(), static_cast<uint16_t>(types.size()), changes), std::runtime_error);
  EXPECT_EQ(bytes("prefabs.scene"), "scene 1 Prefabs\nprefab pavilion\n");
  expect_no_transaction_files();
}

TEST_F(SceneRename, LongKeysRequireCustomNameAndPrefabAndEntityNamespacesStaySeparate) {
  file("root.scene", "scene 1 Root\nprefab hero\nentity hero : hero name=custom\n");
  const std::string long_key(63, 'a');
  auto changes = rename({"root.scene", "hero", false}, long_key);
  editor::publish_scene_rename(root, changes);
  EXPECT_EQ(bytes("root.scene"), "scene 1 Root\nprefab hero\nentity " + long_key + " : hero name=custom\n");
  changes = rename({"root.scene", "hero", true}, long_key);
  editor::publish_scene_rename(root, changes);
  EXPECT_EQ(bytes("root.scene"), "scene 1 Root\nprefab " + long_key + "\nentity " + long_key + " : " + long_key + " name=custom\n");
}

TEST_F(SceneRename, PublishPreflightsAllFilesAndUndoPreservesExternalEdits) {
  file("prefabs.scene", "scene 1 Prefabs\nprefab pavilion\n");
  file("root.scene", "scene 1 Root\ninclude prefabs.scene\nentity prop : pavilion\n");
  const auto changes = rename({"prefabs.scene", "pavilion", true}, "gazebo");
  file("root.scene", bytes("root.scene") + "# external\n");
  EXPECT_THROW(editor::publish_scene_rename(root, changes), std::runtime_error);
  EXPECT_EQ(bytes("prefabs.scene"), "scene 1 Prefabs\nprefab pavilion\n");
  EXPECT_EQ(bytes("root.scene"), "scene 1 Root\ninclude prefabs.scene\nentity prop : pavilion\n# external\n");
  file("root.scene", "scene 1 Root\ninclude prefabs.scene\nentity prop : pavilion\n");
  editor::publish_scene_rename(root, changes);
  file("root.scene", bytes("root.scene") + "# newer external\n");
  EXPECT_THROW(editor::publish_scene_rename(root, changes, true), std::runtime_error);
  EXPECT_EQ(bytes("prefabs.scene"), "scene 1 Prefabs\nprefab gazebo\n");
  EXPECT_EQ(bytes("root.scene"), "scene 1 Root\ninclude prefabs.scene\nentity prop : gazebo\n# newer external\n");
  expect_no_transaction_files();
}

#ifdef _WIN32
TEST_F(SceneRename, MidPublicationFailureRestoresPreviouslyPublishedFiles) {
  const std::string prefab = "scene 1 Prefabs\nprefab pavilion\n";
  const std::string consumer = "scene 1 Root\ninclude a-prefabs.scene\nentity prop : pavilion\n";
  file("a-prefabs.scene", prefab);
  file("z-root.scene", consumer);
  const auto changes = rename({"a-prefabs.scene", "pavilion", true}, "gazebo");
  ASSERT_EQ(changes.size(), 2u);
  ASSERT_EQ(changes.front().path, "a-prefabs.scene");
  // Permit all reads/writes but deny delete-sharing: preflight and staging work,
  // then Windows rejects renaming the second original after the first publishes.
  const HANDLE lock = CreateFileW((root / "z-root.scene").c_str(), GENERIC_READ,
    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  ASSERT_NE(lock, INVALID_HANDLE_VALUE);
  EXPECT_THROW(editor::publish_scene_rename(root, changes), std::runtime_error);
  CloseHandle(lock);
  EXPECT_EQ(bytes("a-prefabs.scene"), prefab);
  EXPECT_EQ(bytes("z-root.scene"), consumer);
  expect_no_transaction_files();
}
#endif
