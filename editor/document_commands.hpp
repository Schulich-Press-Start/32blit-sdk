#pragma once

#include "safety_copy.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace editor {
  /// @brief A file that could not be saved before a game start.
  struct SaveProblem {
    /// Project-relative path.
    std::string path;
    /// Why it was not saved.
    std::string message;
    /// Shows the file in its panel.
    std::function<void()> show;
  };

  /// @brief Appends a file's name to a menu label, for example "Save Sprite (player.sprite.json)".
  /// @param label Label without the file.
  /// @param path Project-relative path; empty leaves the label unchanged.
  /// @return The label naming the file.
  inline std::string file_label(std::string label, const std::string &path) {
    if(path.empty()) return label;
    return label + " (" + std::filesystem::u8path(path).filename().u8string() + ')';
  }

  /// @brief The Save, Undo, Redo and Revert commands of one kind of editor document.
  ///
  /// The File and Edit menus, their shortcuts and Save All act through this interface on the document of the panel the
  /// user last worked in (Workspace::edit_panel()). A new document panel implements it once and registers it in a
  /// DocumentCommandTable.
  class DocumentCommands {
  public:
    /// @brief Destroys the commands; the table owns them through this base.
    virtual ~DocumentCommands() = default;
    /// @brief Reports whether the panel has a document the commands act on.
    /// @return False to show the table's fallback instead, for example while no tab is open.
    virtual bool available() const { return true; }
    /// @brief The kind of file named in menu labels.
    /// @return Text such as "Sprite" or "Effect".
    virtual const char *kind() const = 0;
    /// @brief The file Undo, Redo and Revert change.
    /// @return Project-relative path; empty when none.
    virtual std::string path() const = 0;
    /// @brief Reports whether Save would write something.
    /// @return True when the active file has unsaved edits.
    virtual bool dirty() const = 0;
    /// @brief Builds the Save menu label and the paths its tooltip shows.
    /// @param label Receives the label, such as "Save Sprite (player.sprite.json)".
    /// @param paths Receives the project-relative paths Save writes, one per line.
    virtual void save_label(std::string &label, std::string &paths) const {
      paths = path();
      label = file_label(std::string("Save ") + kind(), paths);
    }
    /// @brief An extra line for the Save tooltip.
    /// @return Text starting with a newline, or an empty string.
    virtual const char *save_note() const { return ""; }
    /// @brief Saves the active file. Errors show in the panel.
    virtual void save() = 0;
    /// @brief Reports whether Undo or Redo would change something.
    /// @param redo True to ask about Redo.
    /// @return True when history() would change the active file.
    virtual bool can_history(bool redo) const = 0;
    /// @brief Undoes or redoes one step in the active file.
    /// @param redo True for Redo.
    virtual void history(bool redo) = 0;
    /// @brief Reports whether the File menu offers Revert for this kind of document.
    /// @return False to hide the menu item.
    virtual bool revertible() const { return true; }
    /// @brief Reports whether Revert would discard something.
    /// @return True when the active file has edits to discard.
    virtual bool can_revert() const { return dirty(); }
    /// @brief Captures the revert of the active file; the menu runs it once the user confirms.
    /// @return The action that discards the file's unsaved edits.
    virtual std::function<void()> revert() = 0;
    /// @brief A warning shown in the Revert confirmation.
    /// @return Text, or null when none.
    virtual const char *revert_note() const { return nullptr; }
    /// @brief Reports whether any file of this kind has unsaved edits, so Save All is offered.
    /// @return True when save_all() would write something.
    virtual bool unsaved() const = 0;
    /// @brief Saves every file of this kind that has unsaved edits (Save All). Errors show in each panel.
    virtual void save_all() = 0;
    /// @brief Lists the files of this kind that still have unsaved edits after save_all(), with the reason.
    /// @param problems Receives one entry per file.
    virtual void save_problems(std::vector<SaveProblem> &problems) const = 0;
    /// @brief Saves every file of this kind that a game start needs, and lists the ones that could not be saved.
    /// @param problems Receives one entry per file.
    virtual void save_to_run(std::vector<SaveProblem> &problems) {
      save_all();
      save_problems(problems);
    }
#ifndef __EMSCRIPTEN__
    /// @brief Lists every document of this kind with unsaved edits, for the safety copies.
    /// @param files Receives one entry per document.
    virtual void unsaved_files(std::vector<UnsavedFile> &files) const = 0;
    /// @brief Opens a document with the content of a safety copy, as one unsaved Undo step on top of the file on disk.
    /// @param kind UnsavedFile::kind of the copied document.
    /// @param path UnsavedFile::path of the copied document.
    /// @param content Content to restore.
    /// @return False when the copy belongs to another kind of document.
    /// @throws std::exception When the document cannot be opened or does not accept the content.
    virtual bool restore_copy(const std::string &kind, const std::string &path, const SafetyContent &content) = 0;
#endif
  };

  /// @brief The commands shown while the edited panel has no document: every command is disabled.
  class NoDocumentCommands final : public DocumentCommands {
  public:
    /// @param kind The kind of file the disabled menu items name.
    explicit NoDocumentCommands(const char *kind) : kind_(kind) {}
    const char *kind() const override { return kind_; }
    std::string path() const override { return {}; }
    bool dirty() const override { return false; }
    void save() override {}
    bool can_history(bool) const override { return false; }
    void history(bool) override {}
    std::function<void()> revert() override { return {}; }
    bool unsaved() const override { return false; }
    void save_all() override {}
    void save_problems(std::vector<SaveProblem> &) const override {}
#ifndef __EMSCRIPTEN__
    void unsaved_files(std::vector<UnsavedFile> &) const override {}
    bool restore_copy(const std::string &, const std::string &, const SafetyContent &) override { return false; }
#endif

  private:
    const char *kind_;
  };

  /// @brief Commands for a panel of tabs, one file per tab: SpriteAssets and TilesetAssets.
  ///
  /// `Assets` provides `active_path()`, `active_dirty()`, `dirty()`, `can_history(redo)`, `history(redo)`,
  /// `save(all)`, `revert(path)`, `open(path)` and `each_unsaved(visit)`, which calls `visit(path, error)` per edited tab.
  /// On desktop it also provides `unsaved_files(kind, files)` and `restore_copy(path, bytes)`.
  /// @tparam Assets The panel type.
  template<class Assets> class TabbedAssetCommands final : public DocumentCommands {
  public:
    /// @param assets The panel.
    /// @param kind The kind of file the menus name.
    /// @param show Brings the panel to the front.
    /// @param saved Runs after the panel saved files, for example to reload maps that draw a saved tileset.
    TabbedAssetCommands(Assets &assets, const char *kind, std::function<void()> show, std::function<void()> saved = {})
      : assets_(assets), kind_(kind), show_(std::move(show)), saved_(std::move(saved)) {}
    bool available() const override { return !assets_.active_path().empty(); }
    const char *kind() const override { return kind_; }
    std::string path() const override { return assets_.active_path(); }
    bool dirty() const override { return assets_.active_dirty(); }
    void save() override {
      assets_.save(false);
      if(saved_) saved_();
    }
    bool can_history(bool redo) const override { return assets_.can_history(redo); }
    void history(bool redo) override { assets_.history(redo); }
    std::function<void()> revert() override {
      return [&assets = assets_, path = assets_.active_path()] { assets.revert(path); };
    }
    bool unsaved() const override { return assets_.dirty(); }
    void save_all() override {
      if(!assets_.dirty()) return;
      assets_.save(true);
      if(saved_) saved_();
    }
    void save_problems(std::vector<SaveProblem> &problems) const override {
      assets_.each_unsaved([&](const std::string &path, const std::string &error) {
        problems.push_back({path, error, [&assets = assets_, path, show = show_] {
          assets.open(path);
          show();
        }});
      });
    }
#ifndef __EMSCRIPTEN__
    void unsaved_files(std::vector<UnsavedFile> &files) const override { assets_.unsaved_files(kind_, files); }
    bool restore_copy(const std::string &kind, const std::string &path, const SafetyContent &content) override {
      if(kind != kind_) return false;
      assets_.restore_copy(path, content.files.at(0).bytes);
      show_();
      return true;
    }
#endif

  private:
    Assets &assets_;
    const char *kind_;
    std::function<void()> show_, saved_;
  };

  /// @brief The registered DocumentCommands, looked up by the panel the user last worked in.
  ///
  /// Each kind of document registers once, for every panel that edits it. Save All runs in registration order.
  /// @tparam Count Number of panel IDs.
  template<std::size_t Count> class DocumentCommandTable {
  public:
    /// @param none Commands for a panel without a document; every command should be disabled.
    explicit DocumentCommandTable(std::unique_ptr<DocumentCommands> none) : none_(std::move(none)) {}
    /// @brief Registers one kind of document for the panels that edit it.
    /// @param panels Panel IDs below `Count`.
    /// @param commands The document's commands.
    /// @return The registered commands.
    /// @throws std::logic_error When a panel ID is out of range or already registered.
    DocumentCommands &add(std::initializer_list<std::size_t> panels, std::unique_ptr<DocumentCommands> commands) {
      for(const auto panel : panels)
        if(panel >= Count || panels_[panel]) throw std::logic_error("Each panel registers one document type.");
      for(const auto panel : panels) panels_[panel] = commands.get();
      owned_.push_back(std::move(commands));
      return *owned_.back();
    }
    /// @brief The commands Save, Undo, Redo and Revert act on.
    /// @param panel The edited panel; out-of-range IDs (such as PanelCount) select the fallback.
    /// @return The panel's commands while it has a document, otherwise the fallback.
    DocumentCommands &active(std::size_t panel) const {
      auto *commands = panel < Count ? panels_[panel] : nullptr;
      return commands && commands->available() ? *commands : *none_;
    }
    /// @brief Reports whether any registered document has unsaved edits.
    /// @return True when Save All would write something.
    bool unsaved() const {
      return std::any_of(owned_.begin(), owned_.end(), [](const auto &commands) { return commands->unsaved(); });
    }
    /// @brief Saves every registered document with unsaved edits, in registration order.
    void save_all() {
      for(const auto &commands : owned_) commands->save_all();
    }
    /// @brief Lists every file with unsaved edits.
    /// @return One entry per file, with the reason when its last save failed.
    std::vector<SaveProblem> save_problems() const {
      std::vector<SaveProblem> problems;
      for(const auto &commands : owned_) if(commands->unsaved()) commands->save_problems(problems);
      return problems;
    }
#ifndef __EMSCRIPTEN__
    /// @brief Lists every document with unsaved edits, for the safety copies.
    /// @param files Receives one entry per document.
    void unsaved_files(std::vector<UnsavedFile> &files) const {
      for(const auto &commands : owned_) commands->unsaved_files(files);
    }
    /// @brief Restores a safety copy; see DocumentCommands::restore_copy().
    /// @return False when no registered document has that kind.
    bool restore_copy(const std::string &kind, const std::string &path, const SafetyContent &content) {
      return std::any_of(owned_.begin(), owned_.end(), [&](const auto &commands) { return commands->restore_copy(kind, path, content); });
    }
#endif
    /// @brief Saves every unsaved document, then starts the game only when all of them were saved.
    /// @param start Starts the game.
    /// @return The files that could not be saved; empty when `start` ran.
    std::vector<SaveProblem> save_then_run(const std::function<void()> &start) {
      std::vector<SaveProblem> problems;
      for(const auto &commands : owned_) if(commands->unsaved()) commands->save_to_run(problems);
      if(problems.empty()) start();
      return problems;
    }

  private:
    std::unique_ptr<DocumentCommands> none_;
    std::vector<std::unique_ptr<DocumentCommands>> owned_;
    std::array<DocumentCommands *, Count> panels_{};
  };
}
