#include "../three_d_descriptor.hpp"
#include "check.hpp"

#include <fstream>
#include <string>

namespace {
  namespace fs = std::filesystem;
  using editor::test::TemporaryFolder;
  using editor::test::throws;

  void write(const fs::path &path, const std::string &text) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << text;
  }

  const std::string material = R"({"version":1,"color":[255,192,128],"texture":""})";
  // An imported model's folder and material names, as Import Model writes them.
  const std::string imported_folder = "assets/obj/i5cc45ba176a4712c/";

  std::string mesh(const std::string &material_path) {
    return R"({"version":1,"vertices":[[0,0,0,0,0,1,0,0],[1,0,0,0,0,1,1,0],[0,1,0,0,0,1,0,1]],)"
           R"("primitives":[{"indices":[0,1,2],"material":")" + material_path + R"("}]})";
  }

  // Saving stages the new contents in `<file>.editor-save/<file name>`, which is longer than the 63-byte asset path
  // limit for ordinary names. The check must apply the limit to the file being saved, not to that copy.
  void materials_at_ordinary_paths_pass() {
    TemporaryFolder folder;
    for(const std::string &path : {std::string("assets/material/warm.material.json"), imported_folder + "m0.material.json"}) {
      write(folder.root / fs::u8path(path), R"({"version":1,"color":[255,255,255],"texture":""})");
      editor::check_three_d_descriptor(folder.root, fs::u8path(path), material);
    }
    // A new material checks before its file exists.
    editor::check_three_d_descriptor(folder.root, "assets/material/new.material.json", material);
  }

  void meshes_at_ordinary_paths_pass_with_their_materials() {
    TemporaryFolder folder;
    const auto material_path = imported_folder + "m0.material.json";
    write(folder.root / fs::u8path(material_path), material);
    const auto mesh_path = fs::u8path(imported_folder + "gradient_cube.mesh.json");
    write(folder.root / mesh_path, "{}");
    editor::check_three_d_descriptor(folder.root, mesh_path, mesh(material_path));
    CHECK(throws([&] { editor::check_three_d_descriptor(folder.root, mesh_path, mesh(imported_folder + "m9.material.json")); }));
  }

  void invalid_contents_and_paths_are_still_rejected() {
    TemporaryFolder folder;
    const fs::path path = "assets/material/warm.material.json";
    CHECK(throws([&] { editor::check_three_d_descriptor(folder.root, path, "{"); }));
    CHECK(throws([&] { editor::check_three_d_descriptor(folder.root, path, R"({"version":2})"); }));
    CHECK(throws([&] { editor::check_three_d_descriptor(folder.root, path, R"({"version":1,"color":[300,0,0]})"); }));
    const std::string long_texture = "assets/textures/" + std::string(48, 'x') + ".png";
    CHECK(throws([&] {
      editor::check_three_d_descriptor(folder.root, path, R"({"version":1,"texture":")" + long_texture + R"("})");
    }));
    const auto long_path = fs::u8path("assets/material/" + std::string(40, 'x') + ".material.json");
    CHECK(throws([&] { editor::check_three_d_descriptor(folder.root, long_path, material); }));
    // Other files are not 3D descriptors.
    editor::check_three_d_descriptor(folder.root, "notes.txt", "{");
  }
}

int main() {
  materials_at_ordinary_paths_pass();
  meshes_at_ordinary_paths_pass_with_their_materials();
  invalid_contents_and_paths_are_still_rejected();
  std::puts("3D descriptor save checks passed");
  return EXIT_SUCCESS;
}
