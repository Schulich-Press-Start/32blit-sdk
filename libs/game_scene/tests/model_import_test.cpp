#include <gtest/gtest.h>
#include "model_import.hpp"
#include "project_assets.hpp"
#include "scene_3d_assets.hpp"

#include <atomic>
#include <array>
#include <iomanip>
#include <sstream>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <set>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
  namespace fs = std::filesystem;
  using Json = nlohmann::json;

  std::string read(const fs::path &file) {
    std::ifstream input(file,std::ios::binary);
    return {std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};
  }
  void put(const fs::path &file,const std::string &bytes) {
    fs::create_directories(file.parent_path());
    std::ofstream output(file,std::ios::binary);
    output.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
    ASSERT_TRUE(output.good()) << file;
  }
  std::map<std::string,std::string> snapshot(const fs::path &root) {
    std::map<std::string,std::string> files;
    for(const auto &entry : fs::recursive_directory_iterator(root))
      if(entry.is_regular_file()) files.emplace(entry.path().lexically_relative(root).generic_u8string(),read(entry.path()));
    return files;
  }
  std::string explanation(const sdk::ModelImportResult &result) {
    std::string text;
    for(const auto &diagnostic : result.diagnostics)
      text+=diagnostic.file.u8string()+":"+std::to_string(diagnostic.line)+" "+diagnostic.message+"\n";
    return text;
  }

  // Independent unkeyed SHA-256 reproduces a project author's ability to
  // recompute the former integrity checksum; it is not ownership evidence.
  std::string sha256(std::string_view bytes) {
    constexpr std::array<uint32_t,64> k{{
      0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
      0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
      0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
      0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
      0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
      0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
      0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
      0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2}};
    std::array<uint32_t,8> h{{0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19}};
    const auto rotate=[](uint32_t value,unsigned bits){return (value>>bits)|(value<<(32-bits));};
    std::string padded(bytes); padded+=char(0x80);
    while(padded.size()%64!=56) padded+='\0';
    for(int shift=56;shift>=0;shift-=8) padded+=char((uint64_t(bytes.size())*8)>>shift);
    for(size_t offset=0;offset<padded.size();offset+=64) {
      std::array<uint32_t,64> w{};
      for(size_t i=0;i<64;++i) w[i/4]|=uint32_t(static_cast<unsigned char>(padded[offset+i]))<<(24-8*(i%4));
      for(size_t i=16;i<64;++i) w[i]=w[i-16]+(rotate(w[i-15],7)^rotate(w[i-15],18)^(w[i-15]>>3))+
        w[i-7]+(rotate(w[i-2],17)^rotate(w[i-2],19)^(w[i-2]>>10));
      auto a=h[0],b=h[1],c=h[2],d=h[3],e=h[4],f=h[5],g=h[6],last=h[7];
      for(size_t i=0;i<64;++i) {
        const auto t1=last+(rotate(e,6)^rotate(e,11)^rotate(e,25))+((e&f)^((~e)&g))+k[i]+w[i];
        const auto t2=(rotate(a,2)^rotate(a,13)^rotate(a,22))+((a&b)^(a&c)^(b&c));
        last=g;g=f;f=e;e=d+t1;d=c;c=b;b=a;a=t1+t2;
      }
      h[0]+=a;h[1]+=b;h[2]+=c;h[3]+=d;h[4]+=e;h[5]+=f;h[6]+=g;h[7]+=last;
    }
    std::ostringstream result; result<<std::hex<<std::setfill('0');
    for(auto word:h) result<<std::setw(8)<<word;
    return result.str();
  }
  std::string hmac256(std::string_view key,std::string_view bytes) {
    std::string inner(64,char(0x36)),outer(64,char(0x5c));
    for(size_t i=0;i<key.size();++i) {inner[i]^=key[i];outer[i]^=key[i];}
    inner+=bytes;
    const auto hash=sha256(inner);
    for(size_t i=0;i<hash.size();i+=2) outer+=char(std::stoul(hash.substr(i,2),nullptr,16));
    return sha256(outer);
  }

  // Actual PNG fixtures, encoded as uncompressed zlib streams. This exercises
  // the production ProjectAssets decoder, including alpha and dimension checks.
  void be32(std::string &out,uint32_t value) {
    for(int shift=24;shift>=0;shift-=8) out+=char(value>>shift);
  }
  uint32_t crc32(const std::string &bytes) {
    uint32_t crc=0xffffffff;
    for(unsigned char byte : bytes) {
      crc^=byte;
      for(int bit=0;bit<8;++bit) crc=(crc>>1)^((crc&1)?0xedb88320:0);
    }
    return ~crc;
  }
  void chunk(std::string &png,const std::string &type,const std::string &bytes) {
    be32(png,static_cast<uint32_t>(bytes.size()));
    png+=type; png+=bytes; be32(png,crc32(type+bytes));
  }
  std::string png(unsigned width,unsigned height,unsigned char alpha=255) {
    std::string result="\x89PNG\r\n\x1a\n";
    std::string header;
    be32(header,width); be32(header,height);
    header+=char(8); header+=char(6); header.append(3,'\0');
    chunk(result,"IHDR",header);
    std::string pixels;
    for(unsigned y=0;y<height;++y) {
      pixels+='\0';
      for(unsigned x=0;x<width;++x) { pixels+=char(255); pixels+=char(100); pixels+=char(20); pixels+=char(alpha); }
    }
    std::string deflate="\x78\x01";
    deflate+=char(1);
    const uint16_t size=static_cast<uint16_t>(pixels.size()),inverse=uint16_t(~size);
    deflate+=char(size); deflate+=char(size>>8); deflate+=char(inverse); deflate+=char(inverse>>8);
    deflate+=pixels;
    uint32_t a=1,b=0;
    for(unsigned char byte : pixels) { a=(a+byte)%65521; b=(b+a)%65521; }
    be32(deflate,(b<<16)|a);
    chunk(result,"IDAT",deflate); chunk(result,"IEND",{});
    return result;
  }

  class ObjImportBoundary : public testing::Test {
  protected:
    fs::path workspace,root,source;
    sdk::ModelImportOptions options;
    static constexpr const char *mesh="assets/model.mesh.json";
    void SetUp() override {
      static std::atomic<unsigned> serial{0};
      for(;;) {
        workspace=fs::temp_directory_path()/("sdk-obj-import-test-"+std::to_string(serial.fetch_add(1)));
        if(fs::create_directory(workspace)) break;
      }
      root=workspace/"project"; source=workspace/"external";
      fs::create_directory(root); fs::create_directory(source);
      options.trusted_state_directory=workspace/"private-state";
    }
    void TearDown() override { std::error_code ignored; fs::remove_all(workspace,ignored); }
    std::string triangle(float x=1) {
      return "v 0 0 0\nv "+std::to_string(x)+" 0 0\nv 0 1 0\nf 1 2 3\n";
    }
    void textured() {
      put(source/"model.obj","mtllib model.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 0 1\nusemtl paint\nf 1/1 2/2 3/3\n");
      put(source/"model.mtl","newmtl paint\nKd 0.5 1 0\nmap_Kd paint.png\n");
      put(source/"paint.png",png(2,2));
    }
    sdk::ModelImportResult first() { return sdk::import_model(source/"model.obj",root,mesh,options); }
    sdk::ModelImportResult again(const fs::path &override_source={}) { return sdk::reimport_model(root,mesh,override_source,options); }
    Json provenance() { return Json::parse(read(root/fs::u8path(std::string(mesh)+".import.json"))); }
  };

  // Every string value in a record, so a test can inspect each recorded path.
  void string_values(const Json &value,std::vector<std::string> &out) {
    if(value.is_string()) out.push_back(value.get<std::string>());
    else if(value.is_structured()) for(const auto &child : value) string_values(child,out);
  }
  void expect_no_host_paths(const Json &record,const fs::path &workspace) {
    std::vector<std::string> values;
    string_values(record,values);
    for(const auto &value : values) {
      EXPECT_FALSE(fs::u8path(value).has_root_path()) << value;
      EXPECT_EQ(value.find('\\'),std::string::npos) << value;
      EXPECT_EQ(value.find(workspace.filename().u8string()),std::string::npos) << value;
    }
  }

  // Little-endian float bytes for glTF buffers.
  std::string floats(std::initializer_list<float> values) {
    std::string bytes(values.size()*sizeof(float),'\0');
    std::memcpy(bytes.data(),values.begin(),bytes.size());
    return bytes;
  }
  void le32(std::string &out,uint32_t value) {
    for(int shift=0;shift<32;shift+=8) out+=char(value>>shift);
  }
  std::string glb(std::string json,std::string bin) {
    while(json.size()%4) json+=' ';
    while(bin.size()%4) bin+='\0';
    std::string out="glTF";
    le32(out,2); le32(out,uint32_t(12+8+json.size()+8+bin.size()));
    le32(out,uint32_t(json.size())); out+="JSON"; out+=json;
    le32(out,uint32_t(bin.size())); out+="BIN"; out+='\0'; out+=bin;
    return out;
  }
  std::string base64(const std::string &bytes) {
    static const char table[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for(size_t i=0;i<bytes.size();i+=3) {
      uint32_t chunk=uint32_t(uint8_t(bytes[i]))<<16;
      if(i+1<bytes.size()) chunk|=uint32_t(uint8_t(bytes[i+1]))<<8;
      if(i+2<bytes.size()) chunk|=uint32_t(uint8_t(bytes[i+2]));
      out+=table[(chunk>>18)&63]; out+=table[(chunk>>12)&63];
      out+=i+1<bytes.size()?table[(chunk>>6)&63]:'=';
      out+=i+2<bytes.size()?table[chunk&63]:'=';
    }
    return out;
  }
  // One non-indexed triangle list: POSITION then optional COLOR_0, both VEC3 floats.
  Json triangle_gltf(size_t vertices,bool colored) {
    const size_t length=vertices*12;
    Json json=Json::parse(R"({"asset":{"version":"2.0"},"buffers":[{}],"bufferViews":[{"buffer":0,"byteOffset":0}],
      "accessors":[{"bufferView":0,"componentType":5126,"type":"VEC3"}],
      "meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],"nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0})");
    json["buffers"][0]["byteLength"]=colored?length*2:length;
    json["bufferViews"][0]["byteLength"]=length;
    json["accessors"][0]["count"]=vertices;
    if(colored) {
      json["bufferViews"].push_back(Json{{"buffer",0},{"byteOffset",length},{"byteLength",length}});
      json["accessors"].push_back(Json{{"bufferView",1},{"componentType",5126},{"count",vertices},{"type","VEC3"}});
      json["meshes"][0]["primitives"][0]["attributes"]["COLOR_0"]=1;
    }
    return json;
  }

  class ModelImportFormats : public ObjImportBoundary {
  protected:
    sdk::ModelImportResult import(const std::string &name) { return sdk::import_model(source/name,root,mesh,options); }
    Json descriptor() { return Json::parse(read(root/mesh)); }
    Json material(const Json &primitive) { return Json::parse(read(root/fs::u8path(primitive.at("material").get<std::string>()))); }
    bool has_diagnostic(const sdk::ModelImportResult &result,const std::string &text) {
      return explanation(result).find(text)!=std::string::npos;
    }
  };
}

TEST_F(ObjImportBoundary, ConcaveNegativeIndicesPreserveAreaWindingAndUvFlip) {
  put(source/"model.obj","o concave\ng left right\nv 0 0 0\nv 2 0 0\nv 2 2 0\nv 1 1 0\nv 0 2 0\n"
                          "vt 0 0\nvt 1 0\nvt 1 1\nvt .5 .5\nvt 0 1\n"
                          "f -5/-5 -4/-4 -3/-3 -2/-2 -1/-1\n");
  const auto imported=first();
  ASSERT_TRUE(imported) << explanation(imported);
  sdk::ProjectAssets assets(root);
  const auto decoded=assets.mesh3d(mesh);
  ASSERT_EQ(decoded->primitives.size(),1u);
  EXPECT_EQ(decoded->primitives[0].name,"o:concave | g:left right");
  const auto descriptor=Json::parse(read(root/mesh));
  const auto &indices=descriptor["primitives"][0]["indices"];
  ASSERT_EQ(indices.size(),9u);
  double area=0;
  for(size_t i=0;i<indices.size();i+=3) {
    const auto &a=descriptor["vertices"][indices[i].get<size_t>()];
    const auto &b=descriptor["vertices"][indices[i+1].get<size_t>()];
    const auto &c=descriptor["vertices"][indices[i+2].get<size_t>()];
    const double signed_area=((b[0].get<double>()-a[0].get<double>())*(c[1].get<double>()-a[1].get<double>())-
                              (b[1].get<double>()-a[1].get<double>())*(c[0].get<double>()-a[0].get<double>()))*.5;
    EXPECT_GT(signed_area,0); area+=signed_area;
  }
  EXPECT_DOUBLE_EQ(area,3);
  for(const auto &v : descriptor["vertices"])
    if(v[0]==0 && v[1]==0) EXPECT_EQ(v[7],1);
}

TEST_F(ObjImportBoundary, SmoothingNormalCrossesUvSeamsButOffKeepsHardEdges) {
  const std::string geometry="v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nvt 0 0\nvt 1 0\nvt 0 1\nvt .5 .5\n";
  put(source/"model.obj",geometry+"s 7\nf 1/1 2/2 3/3\nf 1/4 4/3 2/2\n");
  ASSERT_TRUE(first());
  auto descriptor=Json::parse(read(root/mesh));
  unsigned at_origin=0;
  for(const auto &v : descriptor["vertices"]) if(v[0]==0 && v[1]==0 && v[2]==0) {
    ++at_origin;
    EXPECT_NEAR(v[4].get<double>(),std::sqrt(.5),1e-6);
    EXPECT_NEAR(v[5].get<double>(),std::sqrt(.5),1e-6);
  }
  EXPECT_EQ(at_origin,2u);
  put(source/"model.obj",geometry+"s off\nf 1/1 2/2 3/3\nf 1/4 4/3 2/2\n");
  const auto changed=again(source/"model.obj");
  ASSERT_TRUE(changed) << explanation(changed);
  descriptor=Json::parse(read(root/mesh));
  at_origin=0;
  for(const auto &v : descriptor["vertices"]) if(v[0]==0 && v[1]==0 && v[2]==0) {
    ++at_origin;
    EXPECT_TRUE((v[4]==1 && v[5]==0)||(v[4]==0 && v[5]==1));
  }
  EXPECT_EQ(at_origin,2u);
}

TEST_F(ObjImportBoundary, RelatedFileCollisionCannotPublishPartialFirstImport) {
  textured();
  const auto imported=first();
  ASSERT_TRUE(imported) << explanation(imported);
  fs::remove(root/mesh); fs::remove(root/fs::u8path(imported.provenance_path));
  const auto before=snapshot(root);
  const auto collision=first();
  EXPECT_FALSE(collision);
  EXPECT_EQ(snapshot(root),before);
  EXPECT_FALSE(fs::exists(root/mesh));
  EXPECT_FALSE(collision.diagnostics.empty());
}

TEST_F(ObjImportBoundary, ReimportChangesOwnedFilesRetiresRemovedMaterialAndPreservesUnrelatedFiles) {
  textured();
  put(source/"model.mtl",read(source/"model.mtl")+"newmtl unused\nKd 0 0 1\n");
  ASSERT_TRUE(first());
  const auto previous=provenance();
  std::string removed;
  for(const auto &entry : previous["owned"]) {
    const auto path=entry["path"].get<std::string>();
    if(path.find("m1.material.json")!=std::string::npos) removed=path;
  }
  ASSERT_FALSE(removed.empty());
  const auto unrelated=fs::u8path(removed).parent_path()/"user.dat";
  put(root/unrelated,"user-authored bytes");
  put(source/"model.mtl","newmtl paint\nKd 1 0 0\nmap_Kd paint.png\n");
  put(source/"model.obj",read(source/"model.obj")+"o second\ng retained\nf -3/-3 -2/-2 -1/-1\n");
  const auto changed=again(source/"model.obj");
  ASSERT_TRUE(changed) << explanation(changed);
  EXPECT_FALSE(fs::exists(root/fs::u8path(removed)));
  EXPECT_EQ(read(root/unrelated),"user-authored bytes");
  sdk::ProjectAssets assets(root);
  EXPECT_EQ(assets.mesh3d(mesh)->primitives.size(),2u);
}

TEST_F(ObjImportBoundary, ExternalGeneratedEditsRefuseReimportWithoutChangingAnyAssets) {
  textured();
  ASSERT_TRUE(first());
  const auto original_mesh=read(root/mesh);
  put(root/mesh,original_mesh+" ");
  put(source/"model.obj",read(source/"model.obj")+"o changed\nf 1/1 2/2 3/3\n");
  auto before=snapshot(root);
  EXPECT_FALSE(again());
  EXPECT_EQ(snapshot(root),before);
  put(root/mesh,original_mesh);
  const auto current=provenance();
  for(const auto &entry : current["owned"]) {
    const auto path=entry["path"].get<std::string>();
    if(path.find(".material.json")!=std::string::npos) { put(root/fs::u8path(path),read(root/fs::u8path(path))+" "); break; }
  }
  before=snapshot(root);
  EXPECT_FALSE(again());
  EXPECT_EQ(snapshot(root),before);
}

TEST_F(ObjImportBoundary, DecoderRejectsNonPotAndCorruptTexturesBeforePublication) {
  textured();
  for(const auto &bytes : std::vector<std::string>{png(3,2),"not an image"}) {
    put(source/"paint.png",bytes);
    const auto rejected=first();
    EXPECT_FALSE(rejected);
    EXPECT_TRUE(snapshot(root).empty());
    ASSERT_FALSE(rejected.diagnostics.empty());
    EXPECT_EQ(rejected.diagnostics.back().file,source/"model.mtl");
    EXPECT_EQ(rejected.diagnostics.back().line,3u);
  }
  put(source/"paint.png",png(2,2));
  ASSERT_TRUE(first());
  const auto before=snapshot(root);
  put(source/"paint.png",png(2,2,0));
  ASSERT_TRUE(again(source/"model.obj"));
  sdk::ProjectAssets authored(root);
  const auto texture = authored.mesh3d(mesh)->primitives.front().material->texture;
  ASSERT_TRUE(texture);
  EXPECT_EQ(texture->alpha, std::vector<uint8_t>(4, 0));
  EXPECT_NE(snapshot(root),before);
}

TEST_F(ObjImportBoundary, LocalSourceEditsRemainSelectedAcrossRepeatedReimports) {
  put(source/"model.obj",triangle());
  ASSERT_TRUE(first());
  const auto local=root/fs::u8path(provenance()["source_snapshot"].get<std::string>());
  put(local,triangle(3));
  const auto changed=again();
  ASSERT_TRUE(changed) << explanation(changed);
  const auto authored=read(root/mesh);
  const auto again_result=again();
  ASSERT_TRUE(again_result) << explanation(again_result);
  EXPECT_EQ(read(root/mesh),authored);
  EXPECT_EQ(provenance()["source_mode"],"snapshot");
  EXPECT_EQ(read(local),triangle(3));
}

TEST_F(ObjImportBoundary, EditedSnapshotsMayAddMaterialAndTextureDependencies) {
  put(source/"model.obj",triangle());
  ASSERT_TRUE(first());
  const auto local=root/fs::u8path(provenance()["source_snapshot"].get<std::string>());
  put(local,"mtllib added.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 0 1\nusemtl added\nf 1/1 2/2 3/3\n");
  put(local.parent_path()/"added.mtl","newmtl added\nKd 1 1 1\nmap_Kd added.png\n");
  put(local.parent_path()/"added.png",png(2,2));
  const auto changed=again();
  ASSERT_TRUE(changed) << explanation(changed);
  sdk::ProjectAssets assets(root);
  ASSERT_TRUE(assets.mesh3d(mesh)->primitives[0].material->texture);
}

TEST_F(ObjImportBoundary, MissingOriginalFallsBackToEditableSnapshot) {
  put(source/"model.obj",triangle());
  ASSERT_TRUE(first());
  const auto original=read(root/mesh);
  fs::remove(source/"model.obj");
  const auto fallback=again();
  ASSERT_TRUE(fallback) << explanation(fallback);
  EXPECT_EQ(read(root/mesh),original);
}

TEST_F(ObjImportBoundary, ProjectLocalOriginalSourceSurvivesProjectRelocation) {
  const auto local_original=root/"sources"/"model.obj";
  put(local_original,triangle());
  const auto imported=sdk::import_model(local_original,root,mesh,options);
  ASSERT_TRUE(imported) << explanation(imported);
  EXPECT_EQ(provenance()["original_source_project"],"sources/model.obj");
  const auto relocated=workspace/"relocated";
  fs::rename(root,relocated); root=relocated;
  put(root/"sources"/"model.obj",triangle(5));
  const auto changed=again();
  ASSERT_TRUE(changed) << explanation(changed);
  const auto descriptor=Json::parse(read(root/mesh));
  bool updated=false;
  for(const auto &vertex : descriptor["vertices"]) updated=updated || vertex[0]==5;
  EXPECT_TRUE(updated);
  EXPECT_EQ(provenance()["source_mode"],"original");
}

TEST_F(ObjImportBoundary, ProvenanceRecordsNoHostPathsForExternalOrProjectSources) {
  textured();
  const auto imported=first();
  ASSERT_TRUE(imported) << explanation(imported);
  const auto external=provenance();
  EXPECT_EQ(external["original_source"],"model.obj");
  EXPECT_EQ(external["original_source_external"],true);
  EXPECT_EQ(external["original_source_project"],"");
  expect_no_host_paths(external,workspace);
  put(root/"sources"/"model.obj",triangle());
  const auto local=sdk::import_model(root/"sources"/"model.obj",root,"assets/inside.mesh.json",options);
  ASSERT_TRUE(local) << explanation(local);
  const auto inside=Json::parse(read(root/"assets"/"inside.mesh.json.import.json"));
  EXPECT_EQ(inside["original_source"],"sources/model.obj");
  EXPECT_EQ(inside["original_source_external"],false);
  expect_no_host_paths(inside,workspace);
}

TEST_F(ObjImportBoundary, ExternalSourceReimportRebuildsFromSnapshotAndSaysSo) {
  put(source/"model.obj",triangle());
  ASSERT_TRUE(first());
  const auto imported=read(root/mesh);
  put(source/"model.obj",triangle(4));
  const auto rebuilt=again();
  ASSERT_TRUE(rebuilt) << explanation(rebuilt);
  EXPECT_EQ(read(root/mesh),imported);
  EXPECT_NE(explanation(rebuilt).find("only its name (model.obj)"),std::string::npos) << explanation(rebuilt);
  const auto updated=again(source/"model.obj");
  ASSERT_TRUE(updated) << explanation(updated);
  EXPECT_NE(read(root/mesh),imported);
  expect_no_host_paths(provenance(),workspace);
}

TEST_F(ObjImportBoundary, OlderRecordWithAbsoluteSourceStillReimportsAndIsRewrittenPortable) {
  put(source/"model.obj",triangle());
  ASSERT_TRUE(first());
  auto legacy=provenance();
  legacy.erase("authentication");
  legacy.erase("original_source_external");
  legacy["original_source"]=fs::canonical(source/"model.obj").u8string();
  for(auto &entry : legacy["sources"]) entry.erase("external");
  legacy["authentication"]=hmac256(read(options.trusted_state_directory/"ownership.key"),legacy.dump());
  put(root/fs::u8path(std::string(mesh)+".import.json"),legacy.dump(2));
  put(source/"model.obj",triangle(6));
  const auto changed=again();
  ASSERT_TRUE(changed) << explanation(changed);
  const auto descriptor=Json::parse(read(root/mesh));
  bool updated=false;
  for(const auto &vertex : descriptor["vertices"]) updated=updated || vertex[0]==6;
  EXPECT_TRUE(updated);
  EXPECT_EQ(provenance()["original_source"],"model.obj");
  expect_no_host_paths(provenance(),workspace);
}

TEST_F(ObjImportBoundary, UnsupportedGeometryAndUnsafeDependenciesFailWithSourceLine) {
  const std::vector<std::pair<std::string,size_t>> invalid={
    {"v 0 0 0\nv 1 1 0\nv 0 1 0\nv 1 0 0\nf 1 2 3 4\n",5},
    {"v 0 0 0\nv 1 0 0\nv 1 1 1\nv 0 1 0\nf 1 2 3 4\n",5},
    {"v 0 0 0\nv 1 0 0\nv 0 1 0\nf 0 2 3\n",4},
    {"mtllib ../escape.mtl\n",1},
    {"v 0 0 0\nl 1 1\n",2}
  };
  for(const auto &[bytes,line] : invalid) {
    put(source/"model.obj",bytes);
    const auto rejected=first();
    EXPECT_FALSE(rejected);
    EXPECT_TRUE(snapshot(root).empty());
    ASSERT_FALSE(rejected.diagnostics.empty());
    EXPECT_EQ(rejected.diagnostics.back().file,source/"model.obj");
    EXPECT_EQ(rejected.diagnostics.back().line,line);
  }
}

TEST_F(ObjImportBoundary, EditedProvenanceCannotChangeOwnershipOrSourceChoice) {
  put(source/"model.obj",triangle());
  const auto imported=first();
  ASSERT_TRUE(imported) << explanation(imported);
  auto metadata=provenance();
  metadata["original_source"]=(source/"another.obj").u8string();
  put(root/fs::u8path(imported.provenance_path),metadata.dump(2));
  const auto before=snapshot(root);
  const auto rejected=again();
  EXPECT_FALSE(rejected);
  EXPECT_EQ(snapshot(root),before);
  EXPECT_NE(explanation(rejected).find("provenance was edited"),std::string::npos);
}

TEST_F(ObjImportBoundary, ExplicitSourceOverrideCannotDiscardEditedLocalSource) {
  put(source/"model.obj",triangle());
  ASSERT_TRUE(first());
  const auto local=root/fs::u8path(provenance()["source_snapshot"].get<std::string>());
  put(local,triangle(4));
  const auto before=snapshot(root);
  const auto rejected=again(source/"model.obj");
  EXPECT_FALSE(rejected);
  EXPECT_EQ(snapshot(root),before);
  const auto local_import=again();
  EXPECT_TRUE(local_import) << explanation(local_import);
  EXPECT_EQ(read(local),triangle(4));
}

TEST_F(ObjImportBoundary, TransparentAndUnsupportedMaterialMapsAreNotSilentlyLost) {
  textured();
  for(const auto &property : std::vector<std::string>{"d 0.5","map_Ks paint.png","bump paint.png","illum 4"}) {
    put(source/"model.mtl","newmtl paint\n"+property+"\n");
    const auto rejected=first();
    EXPECT_FALSE(rejected);
    EXPECT_TRUE(snapshot(root).empty());
    ASSERT_FALSE(rejected.diagnostics.empty());
    EXPECT_EQ(rejected.diagnostics.back().file,source/"model.mtl");
    EXPECT_EQ(rejected.diagnostics.back().line,2u);
  }
}

#if defined(_WIN32)
TEST_F(ObjImportBoundary, LockedFinalProvenanceRollsBackAlreadyReplacedDependenciesAndMesh) {
  textured();
  ASSERT_TRUE(first());
  const auto before=snapshot(root);
  put(source/"model.mtl","newmtl paint\nKd 1 0 0\nmap_Kd paint.png\n");
  put(source/"model.obj",read(source/"model.obj")+"o updated\nf 1/1 2/2 3/3\n");
  const auto sidecar=root/fs::u8path(std::string(mesh)+".import.json");
  const HANDLE locked=CreateFileW(sidecar.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
  ASSERT_NE(locked,INVALID_HANDLE_VALUE);
  struct Close { HANDLE file; ~Close(){CloseHandle(file);} } close{locked};
  const auto rejected=again(source/"model.obj");
  EXPECT_FALSE(rejected);
  EXPECT_EQ(snapshot(root),before) << explanation(rejected);
}
#endif

TEST_F(ObjImportBoundary, OwnershipIsHmacAuthenticatedWithPrivateExternalKey) {
  EXPECT_EQ(sha256("abc"),"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  put(source/"model.obj",triangle());
  ASSERT_TRUE(first());
  auto metadata=provenance();
  EXPECT_EQ(metadata["version"],2);
  EXPECT_FALSE(metadata.contains("integrity"));
  const auto authentication=metadata["authentication"].get<std::string>();
  metadata.erase("authentication");
  const auto key=read(options.trusted_state_directory/"ownership.key");
  ASSERT_EQ(key.size(),32u);
  EXPECT_EQ(authentication,hmac256(key,metadata.dump()));
  EXPECT_NE(authentication,sha256(metadata.dump()));
  for(const auto &entry:snapshot(root)) EXPECT_NE(entry.second,key);
#if !defined(_WIN32)
  const auto private_bits=fs::perms::group_all|fs::perms::others_all;
  EXPECT_EQ(fs::status(options.trusted_state_directory).permissions()&private_bits,fs::perms::none);
  EXPECT_EQ(fs::status(options.trusted_state_directory/"ownership.key").permissions()&private_bits,fs::perms::none);
#endif
}

TEST_F(ObjImportBoundary, RecomputedShaCannotForgeOwnershipIncludingCanonicalGeneratedNames) {
  textured();
  const auto imported=first();
  ASSERT_TRUE(imported) << explanation(imported);
  const auto original=provenance();
  std::string generated_directory;
  for(const auto &entry:original["owned"]) {
    const auto path=entry["path"].get<std::string>();
    if(path!=mesh) {generated_directory=fs::u8path(path).parent_path().generic_u8string();break;}
  }
  ASSERT_FALSE(generated_directory.empty());
  for(const auto &name:{"user.dat","m9.material.json"}) {
    const auto claimed=generated_directory+"/"+name;
    const std::string authored="unrelated authored file";
    put(root/fs::u8path(claimed),authored);
    auto forged=original;
    forged["owned"].push_back({{"path",claimed},{"sha256",sha256(authored)}});
    forged.erase("authentication");
    const auto recomputed=sha256(forged.dump());
    forged["integrity"]=recomputed;
    // Unkeyed SHA is never a valid HMAC.
    forged["authentication"]=recomputed;
    put(root/fs::u8path(imported.provenance_path),forged.dump(2));
    const auto before=snapshot(root);
    const auto rejected=again();
    EXPECT_FALSE(rejected);
    EXPECT_EQ(snapshot(root),before);
    EXPECT_EQ(read(root/fs::u8path(claimed)),authored);
    EXPECT_NE(explanation(rejected).find("No ownership claims were accepted"),std::string::npos);
    EXPECT_NE(explanation(rejected).find("new output path"),std::string::npos);
  }
}

TEST_F(ObjImportBoundary, CopiedProjectRetainsRelativeAuthenticatedOwnershipButForeignKeyCannotAdoptIt) {
  put(source/"model.obj",triangle());
  put(root/"sources"/"model.obj",triangle());
  ASSERT_TRUE(sdk::import_model(root/"sources"/"model.obj",root,mesh,options));
  const auto copied=workspace/"copied";
  fs::copy(root,copied,fs::copy_options::recursive);
  put(copied/"sources"/"model.obj",triangle(7));
  const auto changed=sdk::reimport_model(copied,mesh,{},options);
  ASSERT_TRUE(changed) << explanation(changed);
  EXPECT_NE(read(copied/mesh),read(root/mesh));
  auto foreign=options;
  foreign.trusted_state_directory=workspace/"foreign-state";
  const auto foreign_project=workspace/"foreign-project";
  fs::create_directory(foreign_project);
  ASSERT_TRUE(sdk::import_model(source/"model.obj",foreign_project,mesh,foreign));
  const auto before=snapshot(copied);
  const auto rejected=sdk::reimport_model(copied,mesh,{},foreign);
  EXPECT_FALSE(rejected);
  EXPECT_EQ(snapshot(copied),before);
  EXPECT_NE(explanation(rejected).find("another user/workstation"),std::string::npos);
}

TEST_F(ObjImportBoundary, UnsignedSidecarAndMissingPrivateKeyRequireNewOutputWithoutChangingProject) {
  put(source/"model.obj",triangle());
  ASSERT_TRUE(first());
  const auto original=provenance();
  auto unsigned_metadata=original;
  unsigned_metadata.erase("authentication"); unsigned_metadata["version"]=1;
  unsigned_metadata["integrity"]=sha256(unsigned_metadata.dump());
  put(root/fs::u8path(std::string(mesh)+".import.json"),unsigned_metadata.dump());
  auto before=snapshot(root);
  const auto unsigned_result=again();
  EXPECT_FALSE(unsigned_result);
  EXPECT_EQ(snapshot(root),before);
  EXPECT_NE(explanation(unsigned_result).find("new output path"),std::string::npos);
  put(root/fs::u8path(std::string(mesh)+".import.json"),original.dump());
  options.trusted_state_directory=workspace/"missing-state";
  before=snapshot(root);
  const auto missing=again();
  EXPECT_FALSE(missing);
  EXPECT_EQ(snapshot(root),before);
  EXPECT_FALSE(fs::exists(options.trusted_state_directory));
  EXPECT_NE(explanation(missing).find("new output path"),std::string::npos);
}

TEST_F(ObjImportBoundary, ReservedStagingNamespaceRejectsBeforeAnyWrites) {
  put(source/"model.obj",triangle());
  for(const auto &path:{".obj-import-0/model.mesh.json",".OBJ-IMPORT-0/model.mesh.json","assets/.obj-import-1/model.mesh.json"}) {
    const auto rejected=sdk::import_model(source/"model.obj",root,path,options);
    EXPECT_FALSE(rejected);
    EXPECT_TRUE(fs::is_empty(root));
    EXPECT_FALSE(fs::exists(options.trusted_state_directory));
    EXPECT_NE(explanation(rejected).find("reserved"),std::string::npos);
  }
}

TEST_F(ObjImportBoundary, OwnershipKeyCannotBeStoredInOrAboveImportedProject) {
  put(source/"model.obj",triangle());
  for(const auto &state:{root/"private-state",workspace}) {
    options.trusted_state_directory=state;
    const auto rejected=first();
    EXPECT_FALSE(rejected);
    EXPECT_TRUE(fs::is_empty(root));
    EXPECT_NE(explanation(rejected).find("separate from"),std::string::npos);
  }
}

TEST_F(ObjImportBoundary, PinnedParentsPreventSwappedLinkPublicationOnFirstImportAndReimport) {
  put(source/"model.obj",triangle());
  for(bool reimport:{false,true}) {
    if(reimport) ASSERT_TRUE(first());
    fs::create_directories(root/"assets");
#if !defined(_WIN32)
    const auto assets_before=snapshot(root/"assets");
#endif
    const auto outside=workspace/(reimport?"outside-reimport":"outside-first");
    fs::create_directory(outside);
    put(outside/"model.mesh.json",reimport?read(root/mesh):"outside authored bytes");
    put(outside/"sentinel","untouched");
    const auto outside_before=snapshot(outside);
    const auto detached=workspace/(reimport?"detached-reimport":"detached-first");
    bool attempted=false,blocked=false;
    options.checkpoint=[&](sdk::ModelImportCheckpoint checkpoint,std::string_view) {
      if(checkpoint!=sdk::ModelImportCheckpoint::ParentsPinned) return;
      attempted=true;
      std::error_code error;
      fs::rename(root/"assets",detached,error);
      if(error) {blocked=true;return;}
      fs::create_directory_symlink(outside,root/"assets");
    };
    const auto result=reimport?again():first();
    options.checkpoint={};
    EXPECT_TRUE(attempted);
    EXPECT_EQ(snapshot(outside),outside_before);
#if defined(_WIN32)
    // Live directory handles deny FILE_SHARE_DELETE.
    EXPECT_TRUE(blocked);
    EXPECT_TRUE(result) << explanation(result);
#else
    EXPECT_FALSE(blocked);
    EXPECT_FALSE(result);
    EXPECT_NE(explanation(result).find("parent changed"),std::string::npos);
    // Also protect the relocated pinned directory itself.
    EXPECT_EQ(snapshot(detached),assets_before);
    fs::remove(root/"assets"); fs::rename(detached,root/"assets");
#endif
    if(!reimport && result) {
      // Reset only importer-created outputs so the second case is legitimate.
      fs::remove_all(root); fs::create_directory(root);
    }
  }
}

TEST_F(ObjImportBoundary, ConcurrentEditDuringRollbackKeepsAuthoredOutputAndRecoveryBackup) {
  put(source/"model.obj",triangle());
  ASSERT_TRUE(first());
  const auto original_mesh=read(root/mesh);
  const auto sidecar=root/fs::u8path(std::string(mesh)+".import.json");
  put(source/"model.obj",triangle(3));
  bool changed=false;
  const auto edit_live=[](const fs::path &path,const std::string &bytes) {
#ifdef _WIN32
    const auto handle=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                                 nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    ASSERT_NE(handle,INVALID_HANDLE_VALUE);
    DWORD written=0;
    const bool complete=WriteFile(handle,bytes.data(),DWORD(bytes.size()),&written,nullptr)&&written==bytes.size();
    CloseHandle(handle);
    ASSERT_TRUE(complete);
#else
    put(path,bytes);
#endif
  };
  options.checkpoint=[&](sdk::ModelImportCheckpoint checkpoint,std::string_view path) {
    if(checkpoint!=sdk::ModelImportCheckpoint::FilePublished || path!=mesh) return;
    changed=true;
    edit_live(root/mesh,"concurrent authored output");
    // A real late provenance hash mismatch forces rollback, not a mocked error.
    edit_live(sidecar,read(sidecar)+" ");
  };
  const auto rejected=again(source/"model.obj");
  EXPECT_TRUE(changed);
  EXPECT_FALSE(rejected);
  EXPECT_EQ(read(root/mesh),"concurrent authored output");
  bool recovered=false;
  for(const auto &entry:fs::directory_iterator(root)) {
    if(entry.path().filename().u8string().compare(0,12,".obj-import-")!=0) continue;
    const auto backup=entry.path()/"backup"/mesh;
    if(fs::exists(backup)) {EXPECT_EQ(read(backup),original_mesh);recovered=true;}
  }
  EXPECT_TRUE(recovered);
}

TEST_F(ObjImportBoundary, RemainingIndexBudgetRejectsLargeFaceBeforeCornerParsingAndTriangulation) {
  std::string obj="v 0 0 0\nv 1 0 0\nv 0 1 0\ns 1\n";
  for(size_t i=0;i<65534;++i) obj+="f 1 2 3\n";
  // One triangle remains: invalid references must never reach index parsing or
  // quadratic polygon validation because 4096 corners exceed that allowance.
  obj+='f';
  for(size_t i=0;i<4096;++i) obj+=" 999999";
  obj+='\n';
  put(source/"model.obj",obj);
  const auto rejected=first();
  EXPECT_FALSE(rejected);
  EXPECT_TRUE(fs::is_empty(root));
  EXPECT_FALSE(fs::exists(options.trusted_state_directory));
  EXPECT_NE(explanation(rejected).find("face workload rejected before triangulation"),std::string::npos);
  ASSERT_FALSE(rejected.diagnostics.empty());
  EXPECT_EQ(rejected.diagnostics.back().line,65539u);
}

TEST_F(ModelImportFormats, GlbColorGradientWritesPerVertexColorStream) {
  const auto bin=floats({0,0,0, 1,0,0, 0,1,0})+floats({1,0,0, 0,1,0, 0,0,1});
  put(source/"gradient.glb",glb(triangle_gltf(3,true).dump(),bin));
  const auto imported=import("gradient.glb");
  ASSERT_TRUE(imported) << explanation(imported);
  const auto mesh_json=descriptor();
  ASSERT_TRUE(mesh_json.contains("colors"));
  ASSERT_EQ(mesh_json["colors"].size(),mesh_json["vertices"].size());
  std::map<std::vector<float>,Json> by_position;
  for(size_t i=0;i<mesh_json["vertices"].size();++i) {
    const auto &v=mesh_json["vertices"][i];
    by_position[{v[0].get<float>(),v[1].get<float>(),v[2].get<float>()}]=mesh_json["colors"][i];
  }
  EXPECT_EQ(by_position.at({0,0,0}),Json({255,0,0}));
  EXPECT_EQ(by_position.at({1,0,0}),Json({0,255,0}));
  EXPECT_EQ(by_position.at({0,1,0}),Json({0,0,255}));
  ASSERT_EQ(mesh_json["primitives"].size(),1u);
}

TEST_F(ModelImportFormats, FlatFaceColorsBecomeOneSubmeshPerColorWithoutStream) {
  const auto bin=floats({0,0,0, 1,0,0, 0,1,0, 2,0,0, 3,0,0, 2,1,0})+
                 floats({1,0,0, 1,0,0, 1,0,0, 0,0,1, 0,0,1, 0,0,1});
  put(source/"faces.glb",glb(triangle_gltf(6,true).dump(),bin));
  const auto imported=import("faces.glb");
  ASSERT_TRUE(imported) << explanation(imported);
  const auto mesh_json=descriptor();
  EXPECT_FALSE(mesh_json.contains("colors"));
  const auto &primitives=mesh_json["primitives"];
  ASSERT_EQ(primitives.size(),2u);
  EXPECT_EQ(material(primitives[0])["color"],Json({255,0,0}));
  EXPECT_EQ(material(primitives[1])["color"],Json({0,0,255}));
  sdk::ProjectAssets assets(root);
  EXPECT_EQ(assets.mesh3d(mesh)->primitives.size(),2u);
}

TEST_F(ModelImportFormats, GltfNodeTransformsAreBakedIntoPositions) {
  auto json=triangle_gltf(3,false);
  json["buffers"][0]["uri"]="data:application/octet-stream;base64,"+base64(floats({0,0,0, 1,0,0, 0,1,0}));
  // The parent translates and the child scales; both apply to the mesh.
  json["nodes"]=Json::parse(R"([{"translation":[10,0,0],"children":[1]},{"scale":[2,2,2],"mesh":0}])");
  put(source/"moved.gltf",json.dump());
  const auto imported=import("moved.gltf");
  ASSERT_TRUE(imported) << explanation(imported);
  std::set<std::vector<float>> positions;
  const auto mesh_json=descriptor();
  for(const auto &v : mesh_json["vertices"]) {
    positions.insert({v[0].get<float>(),v[1].get<float>(),v[2].get<float>()});
    // Flat normal generated for a normal-less primitive.
    EXPECT_EQ(v[5],1);
  }
  EXPECT_EQ(positions,(std::set<std::vector<float>>{{10,0,0},{12,0,0},{10,2,0}}));
}

TEST_F(ModelImportFormats, FbxCubeImportsWithDiffuseColor) {
  put(source/"cube.fbx",R"(; FBX 7.4.0 project file
FBXHeaderExtension:  {
	FBXHeaderVersion: 1003
	FBXVersion: 7400
}
GlobalSettings:  {
	Version: 1000
	Properties70:  {
		P: "UpAxis", "int", "Integer", "",1
		P: "UpAxisSign", "int", "Integer", "",1
		P: "FrontAxis", "int", "Integer", "",2
		P: "FrontAxisSign", "int", "Integer", "",1
		P: "CoordAxis", "int", "Integer", "",0
		P: "CoordAxisSign", "int", "Integer", "",1
		P: "UnitScaleFactor", "double", "Number", "",100
	}
}
Objects:  {
	Geometry: 1000, "Geometry::Cube", "Mesh" {
		Vertices: *24 {
			a: -1,-1,-1,1,-1,-1,1,1,-1,-1,1,-1,-1,-1,1,1,-1,1,1,1,1,-1,1,1
		}
		PolygonVertexIndex: *24 {
			a: 0,3,2,-2,4,5,6,-8,0,1,5,-5,3,7,6,-3,1,2,6,-6,0,4,7,-4
		}
		GeometryVersion: 124
	}
	Model: 2000, "Model::Cube", "Mesh" {
		Version: 232
	}
	Material: 3000, "Material::Paint", "" {
		Version: 102
		ShadingModel: "lambert"
		Properties70:  {
			P: "DiffuseColor", "Color", "", "A",0.2,0.4,0.6
		}
	}
}
Connections:  {
	C: "OO",2000,0
	C: "OO",1000,2000
	C: "OO",3000,2000
}
)");
  const auto imported=import("cube.fbx");
  ASSERT_TRUE(imported) << explanation(imported);
  const auto mesh_json=descriptor();
  ASSERT_EQ(mesh_json["primitives"].size(),1u);
  EXPECT_EQ(mesh_json["primitives"][0]["indices"].size(),36u);
  EXPECT_EQ(material(mesh_json["primitives"][0])["color"],Json({51,102,153}));
  for(const auto &v : mesh_json["vertices"]) {
    // Metre units are kept, and generated flat normals face outward.
    EXPECT_EQ(std::abs(v[0].get<float>()),1.f);
    EXPECT_GT(v[0].get<float>()*v[3].get<float>()+v[1].get<float>()*v[4].get<float>()+v[2].get<float>()*v[5].get<float>(),0.f);
  }
}

TEST_F(ModelImportFormats, ObjVertexColorExtensionImportsColors) {
  put(source/"model.obj","v 0 0 0 1 0 0\nv 1 0 0 0 1 0\nv 0 1 0 0 0 1\nf 1 2 3\n");
  const auto imported=import("model.obj");
  ASSERT_TRUE(imported) << explanation(imported);
  const auto mesh_json=descriptor();
  ASSERT_TRUE(mesh_json.contains("colors"));
  EXPECT_EQ(mesh_json["colors"],Json::parse("[[255,0,0],[0,255,0],[0,0,255]]"));
}

namespace {
  std::string bytes_u8(std::initializer_list<uint8_t> values) {
    return std::string(reinterpret_cast<const char *>(values.begin()),values.size());
  }
  std::string pad4(std::string data) {
    while(data.size()%4) data.push_back('\0');
    return data;
  }
  // Build a 2-joint skinned + animated GLB:
  //   root joint (node 1) at (0,0,0), child joint (node 2) at (0,1,0) relative to root.
  //   Triangle vertices: v0=(0,0,0) 100% root, v1=(1,1,0) 75% child / 25% root (via 4 influences
  //   with two tiny weights that get dropped), v2=(0,2,0) 100% child.
  //   Mesh node 0 carries a decoy translation (99,0,0) that the glTF skinning spec requires ignoring.
  //   Animation "wave" rotates child joint +90° around Z between t=0 and t=1.
  std::string skinned_wave_glb(const std::string &clip_name="wave") {
    const auto positions=floats({0,0,0, 1,1,0, 0,2,0});
    // 4 joints per vertex (UNSIGNED_BYTE, 12 bytes).
    const auto joints=bytes_u8({0,0,0,0,  1,0,1,0,  1,0,0,0});
    // 4 float weights per vertex: v1 has (0.6, 0.2, 0.15, 0.05) where joint 1 appears twice -> 0.75 / 0.25.
    const auto weights=floats({1,0,0,0,  0.6f,0.2f,0.15f,0.05f,  1,0,0,0});
    // Column-major MAT4 inverse bind matrices: root = I, child = translate(0,-1,0).
    const auto ibms=floats({
      1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1,
      1,0,0,0, 0,1,0,0, 0,0,1,0, 0,-1,0,1});
    const auto times=floats({0.0f,1.0f});
    const float s=0.70710678f;
    const auto rots=floats({0,0,0,1,  0,0,s,s});

    std::string bin;
    const auto append=[&](const std::string &chunk) {
      const size_t offset=bin.size();
      bin+=chunk;
      bin=pad4(std::move(bin));
      return std::pair<size_t,size_t>{offset,chunk.size()};
    };
    const auto p_view=append(positions);
    const auto j_view=append(joints);
    const auto w_view=append(weights);
    const auto i_view=append(ibms);
    const auto t_view=append(times);
    const auto r_view=append(rots);

    Json json=Json::parse(R"({
      "asset":{"version":"2.0"},
      "buffers":[{}],
      "bufferViews":[],
      "accessors":[],
      "meshes":[{"primitives":[{"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2}}]}],
      "nodes":[
        {"name":"mesh","mesh":0,"skin":0,"translation":[99,0,0]},
        {"name":"root","children":[2]},
        {"name":"arm","translation":[0,1,0]}
      ],
      "skins":[{"joints":[2,1],"inverseBindMatrices":3}],
      "animations":[{
        "name":"",
        "samplers":[{"input":4,"output":5,"interpolation":"LINEAR"}],
        "channels":[{"sampler":0,"target":{"node":2,"path":"rotation"}}]
      }],
      "scenes":[{"nodes":[0,1]}],
      "scene":0
    })");
    // Swap IBM order to match joints:[2,1] (child first, root second) to test parent-first reordering!
    const auto ibms_swapped=floats({
      1,0,0,0, 0,1,0,0, 0,0,1,0, 0,-1,0,1,
      1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1});
    bin.replace(i_view.first,i_view.second,ibms_swapped);
    // And swap JOINTS_0 indices: joint 0 is node 2 (arm), joint 1 is node 1 (root).
    const auto joints_swapped=bytes_u8({1,0,0,0,  0,1,0,1,  0,0,0,0});
    bin.replace(j_view.first,j_view.second,joints_swapped);

    json["animations"][0]["name"]=clip_name;
    json["buffers"][0]["byteLength"]=bin.size();
    json["bufferViews"]=Json::array({
      {{"buffer",0},{"byteOffset",p_view.first},{"byteLength",p_view.second}},
      {{"buffer",0},{"byteOffset",j_view.first},{"byteLength",j_view.second}},
      {{"buffer",0},{"byteOffset",w_view.first},{"byteLength",w_view.second}},
      {{"buffer",0},{"byteOffset",i_view.first},{"byteLength",i_view.second}},
      {{"buffer",0},{"byteOffset",t_view.first},{"byteLength",t_view.second}},
      {{"buffer",0},{"byteOffset",r_view.first},{"byteLength",r_view.second}}
    });
    json["accessors"]=Json::array({
      {{"bufferView",0},{"componentType",5126},{"count",3},{"type","VEC3"}},
      {{"bufferView",1},{"componentType",5121},{"count",3},{"type","VEC4"}},
      {{"bufferView",2},{"componentType",5126},{"count",3},{"type","VEC4"}},
      {{"bufferView",3},{"componentType",5126},{"count",2},{"type","MAT4"}},
      {{"bufferView",4},{"componentType",5126},{"count",2},{"type","SCALAR"}},
      {{"bufferView",5},{"componentType",5126},{"count",2},{"type","VEC4"}}
    });
    return glb(json.dump(),bin);
  }
}

TEST_F(ModelImportFormats, SkinnedGltfEmitsSkinSkeletonAndAnimation) {
  put(source/"wave.glb",skinned_wave_glb());
  const auto imported=import("wave.glb");
  ASSERT_TRUE(imported) << explanation(imported);

  const auto mesh_json=descriptor();
  ASSERT_TRUE(mesh_json.contains("skin"));
  ASSERT_EQ(mesh_json["vertices"].size(),3u);
  ASSERT_EQ(mesh_json["skin"].size(),3u);
  // Decoy translation [99,0,0] on the skinned mesh node MUST be ignored per glTF 2.0 §3.7.3.2.
  for(const auto &v : mesh_json["vertices"]) EXPECT_LT(std::abs(v[0].get<float>()),5.0f);

  std::string skel_path,anim_path;
  for(const auto &file : imported.related_files) {
    if(file.size()>10 && file.substr(file.size()-10)==".skel.json") skel_path=file;
    if(file.size()>12 && file.substr(file.size()-12)==".anim3d.json") anim_path=file;
  }
  ASSERT_FALSE(skel_path.empty());
  ASSERT_FALSE(anim_path.empty());

  sdk::ProjectAssets assets(root);
  const auto loaded_mesh=assets.mesh3d(mesh);
  const auto loaded_skel=assets.skeleton3d(skel_path);
  const auto loaded_anim=assets.animation3d(anim_path);

  // Parent-first ordering: root (slot 0, parent -1) before arm (slot 1, parent 0) even though
  // glTF skin.joints listed [arm, root].
  ASSERT_EQ(loaded_skel->bones.size(),2u);
  EXPECT_EQ(loaded_skel->bones[0].name,"root");
  EXPECT_EQ(loaded_skel->bones[0].parent,-1);
  EXPECT_EQ(loaded_skel->bones[1].name,"arm");
  EXPECT_EQ(loaded_skel->bones[1].parent,0);
  EXPECT_NEAR(loaded_skel->bones[1].rest.position.y,1.0f,1e-5f);
  EXPECT_NEAR(loaded_skel->bones[1].bind[7],-1.0f,1e-5f);
  EXPECT_TRUE(loaded_skel->bones[1].has_bind);

  // Check vertex skin rows (including merged 0.75/0.25 weights -> 191/64).
  bool saw_blended=false;
  for(size_t i=0;i<loaded_mesh->vertices.size();++i) {
    const auto &row=loaded_mesh->skin[i];
    EXPECT_EQ(int(row.weights[0])+int(row.weights[1]),255);
    if(std::abs(loaded_mesh->vertices[i].position.x-1.0f)<1e-4f) {
      EXPECT_EQ(row.bones[0],1u);
      EXPECT_EQ(row.bones[1],0u);
      EXPECT_EQ(row.weights[0],191u);
      EXPECT_EQ(row.weights[1],64u);
      saw_blended=true;
    }
  }
  EXPECT_TRUE(saw_blended);

  // Animation clip "wave" animates bone 1 (arm) with +90° Z rotation at t=1.
  ASSERT_EQ(loaded_anim->clips.size(),1u);
  EXPECT_EQ(loaded_anim->clips[0].name,"wave");
  ASSERT_EQ(loaded_anim->clips[0].tracks.size(),1u);
  EXPECT_EQ(loaded_anim->clips[0].tracks[0].bone,1u);
  ASSERT_EQ(loaded_anim->clips[0].tracks[0].keys.size(),2u);
  EXPECT_NEAR(loaded_anim->clips[0].tracks[0].keys[1].time,1.0f,1e-5f);
  EXPECT_NEAR(loaded_anim->clips[0].tracks[0].keys[1].pose.position.y,1.0f,1e-5f);
  EXPECT_NEAR(std::fabs(loaded_anim->clips[0].tracks[0].keys[1].pose.rotation_z),0.70710678f,1e-4f);
  EXPECT_NEAR(std::fabs(loaded_anim->clips[0].tracks[0].keys[1].pose.rotation_w),0.70710678f,1e-4f);

  // Reimport succeeds with canonical s0.skel.json and a0.anim3d.json provenance ownership.
  const auto reimported=sdk::reimport_model(root,mesh,{},options);
  ASSERT_TRUE(reimported) << explanation(reimported);
}

TEST_F(ModelImportFormats, SkinnedGltfRespectsImportScaleAndAxes) {
  put(source/"wave.glb",skinned_wave_glb());
  auto opts=options;
  opts.transform=sdk::ModelImportTransform{2.0,sdk::ModelImportAxis::PositiveZ,sdk::ModelImportAxis::NegativeY};
  const auto imported=sdk::import_model(source/"wave.glb",root,mesh,opts);
  ASSERT_TRUE(imported) << explanation(imported);

  std::string skel_path,anim_path;
  for(const auto &file : imported.related_files) {
    if(file.size()>10 && file.substr(file.size()-10)==".skel.json") skel_path=file;
    if(file.size()>12 && file.substr(file.size()-12)==".anim3d.json") anim_path=file;
  }
  sdk::ProjectAssets assets(root);
  const auto skel=assets.skeleton3d(skel_path);
  const auto anim=assets.animation3d(anim_path);
  // Source +Y maps to placed -Z with scale 2 -> arm rest translation (0,1,0) becomes (0,0,-2)
  // and its inverse bind translation (0,-1,0) becomes (0,0,+2).
  EXPECT_NEAR(skel->bones[1].rest.position.z,-2.0f,1e-4f);
  EXPECT_NEAR(skel->bones[1].bind[11],2.0f,1e-4f);
  EXPECT_NEAR(anim->clips[0].tracks[0].keys[1].pose.position.z,-2.0f,1e-4f);
}

TEST_F(ModelImportFormats, SkinnedGltfLongClipNameIsShortenedNotRejected) {
  // convert_animation3d rejects a clip name over 63 bytes (Animator3D::clip's field), so an
  // 80-byte glTF name must be shortened at import, with the change reported.
  const std::string long_name(80,'x');
  put(source/"long_name.glb",skinned_wave_glb(long_name));
  const auto imported=import("long_name.glb");
  ASSERT_TRUE(imported) << explanation(imported);
  EXPECT_TRUE(has_diagnostic(imported,"shortened"));
  std::string anim_path;
  for(const auto &file : imported.related_files)
    if(file.size()>12 && file.substr(file.size()-12)==".anim3d.json") anim_path=file;
  ASSERT_FALSE(anim_path.empty());
  sdk::ProjectAssets assets(root);
  const auto anim=assets.animation3d(anim_path);
  ASSERT_TRUE(anim);
  ASSERT_EQ(anim->clips.size(),1u);
  EXPECT_EQ(anim->clips[0].name.size(),63u);
  EXPECT_EQ(anim->clips[0].name,std::string(63,'x'));
}

TEST_F(ModelImportFormats, SkinnedGltfOver32JointsFallsBackToStatic) {
  auto json=triangle_gltf(3,false);
  Json nodes=Json::array({{{"mesh",0},{"skin",0}}});
  Json joints=Json::array();
  for(int i=1;i<=33;++i) {
    nodes.push_back({{"name","j"+std::to_string(i)}});
    joints.push_back(i);
  }
  json["nodes"]=nodes;
  Json scene_nodes=Json::array();
  for(size_t i=0;i<nodes.size();++i) scene_nodes.push_back(i);
  json["scenes"]=Json::array({{{"nodes",scene_nodes}}});
  json["skins"]=Json::array({{{"joints",joints}}});
  put(source/"many_bones.glb",glb(json.dump(),floats({0,0,0, 1,0,0, 0,1,0})));
  const auto imported=import("many_bones.glb");
  ASSERT_TRUE(imported) << explanation(imported);
  EXPECT_TRUE(has_diagnostic(imported,"33 joints"));
  EXPECT_FALSE(descriptor().contains("skin"));
}

TEST_F(ModelImportFormats, SkinnedGltfWithMultipleSkinsIsRefused) {
  auto json=triangle_gltf(3,false);
  // Two skinned nodes, each with its own mesh and skin, since one mesh per skinned node is typical.
  json["meshes"]=Json::parse(R"([{"primitives":[{"attributes":{"POSITION":0}}]},{"primitives":[{"attributes":{"POSITION":0}}]}])");
  json["nodes"]=Json::parse(R"([{"mesh":0,"skin":0},{"mesh":1,"skin":1},{"name":"a"},{"name":"b"}])");
  json["scenes"]=Json::parse(R"([{"nodes":[0,1,2,3]}])");
  json["skins"]=Json::parse(R"([{"joints":[2]},{"joints":[3]}])");
  put(source/"two_skins.glb",glb(json.dump(),floats({0,0,0, 1,0,0, 0,1,0})));
  const auto imported=import("two_skins.glb");
  EXPECT_FALSE(imported);
  EXPECT_TRUE(has_diagnostic(imported,"More than one skin"));
}

TEST_F(ModelImportFormats, GlbEmbeddedBaseColorTextureIsCopiedIntoProject) {
  const auto image=png(2,2);
  const auto geometry=floats({0,0,0, 1,0,0, 0,1,0})+floats({0,0, 1,0, 0,1});
  auto json=triangle_gltf(3,false);
  json["buffers"][0]["byteLength"]=geometry.size()+image.size();
  json["bufferViews"].push_back(Json{{"buffer",0},{"byteOffset",36},{"byteLength",24}});
  json["bufferViews"].push_back(Json{{"buffer",0},{"byteOffset",geometry.size()},{"byteLength",image.size()}});
  json["accessors"].push_back(Json{{"bufferView",1},{"componentType",5126},{"count",3},{"type","VEC2"}});
  json["meshes"][0]["primitives"][0]["attributes"]["TEXCOORD_0"]=1;
  json["meshes"][0]["primitives"][0]["material"]=0;
  json["materials"]=Json::parse(R"([{"pbrMetallicRoughness":{"baseColorFactor":[1,1,1,1],"baseColorTexture":{"index":0}}}])");
  json["textures"]=Json::parse(R"([{"source":0}])");
  json["images"]=Json::parse(R"([{"bufferView":2,"mimeType":"image/png"}])");
  put(source/"textured.glb",glb(json.dump(),geometry+image));
  const auto imported=import("textured.glb");
  ASSERT_TRUE(imported) << explanation(imported);
  const auto paint=material(descriptor()["primitives"][0]);
  EXPECT_EQ(paint["color"],Json({255,255,255}));
  ASSERT_TRUE(paint.contains("texture"));
  EXPECT_EQ(read(root/fs::u8path(paint["texture"].get<std::string>())),image);
}

TEST_F(ModelImportFormats, ScaleAndAxesPlacePositionsAndNormalsAndReimportRepeatsThem) {
  // A z-up triangle facing +z, as Blender writes it without axis conversion.
  put(source/"model.obj","v 0 0 0\nv 1 0 0\nv 0 1 0\nvn 0 0 1\nf 1//1 2//1 3//1\n");
  options.transform=sdk::ModelImportTransform{2,sdk::ModelImportAxis::PositiveZ,sdk::ModelImportAxis::NegativeY};
  const auto imported=import("model.obj");
  ASSERT_TRUE(imported) << explanation(imported);
  // Source z becomes y and source -y becomes z, then positions double; normals turn but keep unit length.
  const auto placed=[&] {
    std::set<std::vector<float>> positions;
    const auto mesh_json=descriptor();
    for(const auto &v : mesh_json["vertices"]) {
      positions.insert({v[0].get<float>(),v[1].get<float>(),v[2].get<float>()});
      EXPECT_EQ(v[3],0); EXPECT_EQ(v[4],1); EXPECT_EQ(v[5],0);
    }
    return positions;
  };
  const std::set<std::vector<float>> expected{{0,0,0},{2,0,0},{0,0,-2}};
  EXPECT_EQ(placed(),expected);
  EXPECT_EQ(provenance()["transform"],Json::parse(R"({"scale":2.0,"up":"+z","forward":"-y"})"));
  const auto recorded=sdk::recorded_model_import_transform(root,mesh);
  EXPECT_TRUE((recorded==sdk::ModelImportTransform{2,sdk::ModelImportAxis::PositiveZ,sdk::ModelImportAxis::NegativeY}));

  // A reimport without a transform repeats the recorded one.
  options.transform.reset();
  const auto repeated=again();
  ASSERT_TRUE(repeated) << explanation(repeated);
  EXPECT_EQ(placed(),expected);

  // Choosing the default again removes the record and restores the source coordinates.
  options.transform=sdk::ModelImportTransform{};
  ASSERT_TRUE(again());
  EXPECT_FALSE(provenance().contains("transform"));
  std::set<std::vector<float>> original;
  const auto restored=descriptor();
  for(const auto &v : restored["vertices"]) {
    original.insert({v[0].get<float>(),v[1].get<float>(),v[2].get<float>()});
    EXPECT_EQ(v[5],1);
  }
  EXPECT_EQ(original,(std::set<std::vector<float>>{{0,0,0},{1,0,0},{0,1,0}}));
}

TEST_F(ModelImportFormats, DefaultTransformKeepsEveryCoordinateAndRecordsNothing) {
  // Negative zero and inexact decimals must pass through untouched, as they did before transforms existed.
  put(source/"model.obj","v -0 0.1 0.3\nv 1.7 -0 0.3\nv 0.1 2.9 -0\nvn -0 0.6 0.8\nf 1//1 2//1 3//1\n");
  const auto imported=import("model.obj");
  ASSERT_TRUE(imported) << explanation(imported);
  const auto mesh_json=descriptor();
  const std::array<std::array<float,3>,3> source_positions{{{-0.f,.1f,.3f},{1.7f,-0.f,.3f},{.1f,2.9f,-0.f}}};
  std::set<std::string> seen;
  for(const auto &v : mesh_json["vertices"]) {
    const std::array<float,3> position{{v[0].get<float>(),v[1].get<float>(),v[2].get<float>()}};
    bool found=false;
    for(const auto &expected : source_positions)
      if(std::memcmp(expected.data(),position.data(),sizeof(position))==0) found=true;
    EXPECT_TRUE(found) << v.dump();
    seen.insert(v.dump());
  }
  EXPECT_EQ(seen.size(),3u);
  EXPECT_FALSE(provenance().contains("transform"));
  const auto default_bytes=read(root/mesh);
  // An explicit default is the same import, byte for byte.
  options.transform=sdk::ModelImportTransform{};
  ASSERT_TRUE(again());
  EXPECT_EQ(read(root/mesh),default_bytes);
  EXPECT_FALSE(provenance().contains("transform"));
}

TEST_F(ModelImportFormats, ParallelAxesOrBadScaleAreRefusedBeforeWriting) {
  put(source/"model.obj",triangle());
  options.transform=sdk::ModelImportTransform{1,sdk::ModelImportAxis::PositiveY,sdk::ModelImportAxis::NegativeY};
  auto rejected=import("model.obj");
  EXPECT_FALSE(rejected);
  EXPECT_TRUE(has_diagnostic(rejected,"two different source axes"));
  options.transform=sdk::ModelImportTransform{0,sdk::ModelImportAxis::PositiveY,sdk::ModelImportAxis::PositiveZ};
  rejected=import("model.obj");
  EXPECT_FALSE(rejected);
  EXPECT_TRUE(has_diagnostic(rejected,"Import scale"));
  EXPECT_TRUE(fs::is_empty(root));
}
