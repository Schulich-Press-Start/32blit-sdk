#pragma once
#ifndef __EMSCRIPTEN__
#include "process.hpp"
#include "registry.hpp"
#include <nlohmann/json.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <utility>

namespace editor {
/// @brief Runs the SDK's Tiled converter (`blit_tools.py import`) as a background process and reports its result.
///
/// UI orchestration only: the host converter is the sole Tiled parser and publisher.
class TiledImport {
public:
  /// @brief Stops a running conversion and removes its staging folder.
  ~TiledImport() { process_.stop(); cleanup(); }
  /// @brief Reports whether a conversion is running.
  /// @return True until tick() sees the converter exit.
  bool active() const { return process_.active(); }
  /// @brief Converter output and diagnostics so far, capped at the last 128 KiB.
  /// @return Text for the import dialog.
  const std::string &message() const { return message_; }
  /// @brief Takes the converted scene once, so the caller opens it exactly once.
  /// @return Project-relative .scene path after a successful import; nothing otherwise.
  std::optional<std::string> take_scene() { return std::exchange(scene_,std::nullopt); }
  /// @brief Starts a conversion.
  /// @param root Project root.
  /// @param sdk_root SDK folder holding tools/blit-tools/blit_tools.py.
  /// @param source Project-relative .tmx or .tmj file; its dependencies must already be in the project.
  /// @param python Host Python executable with the SDK host tools installed.
  /// @param rasterizer Optional SVG/text rasterizer passed to the converter; empty for its default.
  /// @param local_fonts Acknowledge that text may be baked with locally installed fonts.
  /// @throws std::runtime_error When an import is running, the source or SDK is invalid, or the process cannot start.
  void start(const std::filesystem::path &root,const std::filesystem::path &sdk_root,
             const std::string &source,const std::string &python,const std::string &rasterizer,bool local_fonts) {
    if(active()) throw std::runtime_error("A Tiled import is already running.");
    if(!sdk::valid_project_relative_path(source) || (std::filesystem::u8path(source).extension()!=".tmx" && std::filesystem::u8path(source).extension()!=".tmj"))
      throw std::runtime_error("Choose a project-relative .tmx or .tmj file. Copy its dependencies into the project first.");
    const auto converter=sdk_root/"tools/blit-tools/blit_tools.py";
    if(!std::filesystem::is_regular_file(converter)) throw std::runtime_error("SDK folder does not contain tools/blit-tools/blit_tools.py.");
    if(python.empty()) throw std::runtime_error("Set the host Python executable.");
    cleanup();root_=std::filesystem::canonical(root);scene_.reset();message_.clear();
    const auto stamp=std::chrono::steady_clock::now().time_since_epoch().count();
    staging_=std::filesystem::temp_directory_path()/("32blit-editor-tiled-"+std::to_string(stamp));
    if(!std::filesystem::create_directory(staging_)) throw std::runtime_error("Could not create an isolated converter result directory.");
    std::vector<std::string> args{python,converter.u8string(),"import",source,"--project-dir",root_.u8string(),"--result-json",(staging_/"result.json").u8string()};
    if(!rasterizer.empty()) {args.push_back("--rasterizer");args.push_back(rasterizer);}
    if(local_fonts) args.push_back("--acknowledge-local-fonts");
    try { process_.start(root_,args); }
    catch(...) {cleanup();throw;}
  }
  /// @brief Collects converter output and, once it exits, reads its result manifest. Call once per frame.
  ///
  /// Failures are appended to message(); on success take_scene() returns the converted scene.
  /// @return True when message() or active() changed.
  bool tick() {
    if(!active()) return false;
    const auto output=process_.read_log();
    message_+=output;
    if(message_.size()>128*1024) message_.erase(0,message_.size()-128*1024);
    const auto result=process_.poll();if(!result) return !output.empty();
    message_+=process_.read_log();
    try {
      if(*result) {
        if(message_.find("ModuleNotFoundError:")!=std::string::npos || message_.find("ImportError:")!=std::string::npos)
          message_+="\nHost setup: choose a Python environment with the SDK host tools installed. Use that interpreter's -m pip install on this SDK's tools/blit-tools folder, then retry.";
        throw std::runtime_error("Tiled conversion failed. No converted scene was opened; see converter diagnostics above.");
      }
      std::ifstream input(staging_/"result.json",std::ios::binary|std::ios::ate);
      if(!input || input.tellg()<=0 || input.tellg()>1024*1024) throw std::runtime_error("Converter did not return a bounded result manifest.");
      input.seekg(0);const auto result=nlohmann::json::parse(input);
      const auto scene=result.at("scene").get<std::string>();
      if(result.at("version")!=1 || !sdk::valid_project_relative_path(scene)) throw std::runtime_error("Invalid converter result scene path.");
      const auto file=std::filesystem::canonical(root_/std::filesystem::u8path(scene));
      const auto relative=file.lexically_relative(root_);
      if(relative.empty() || *relative.begin()==".." || file.extension()!=".scene") throw std::runtime_error("Converter result is outside this project.");
      scene_=relative.generic_u8string();
      for(const auto &diagnostic:result.at("diagnostics")) message_+='\n'+diagnostic.value("source","")+": "+diagnostic.value("message","");
      if(result.contains("baked_assets") && !result["baked_assets"].empty()) message_+="\nBaked text/SVG PNGs are visible in the converted native scene. Inspect text glyphs against your intended fonts; host font substitution is not automatically verified.";
      message_+="\nImported native scene: "+*scene_+"\nGenerated files remain converter-owned. Author a scene that includes them to add editable content.";
    } catch(const std::exception &error) {message_+='\n'+std::string(error.what());}
    cleanup();
    return true;
  }
private:
  void cleanup() {if(!staging_.empty()) {std::error_code error;std::filesystem::remove_all(staging_,error);staging_.clear();}}
  Process process_;
  std::filesystem::path root_,staging_;
  std::optional<std::string> scene_;
  std::string message_;
};
}
#endif
