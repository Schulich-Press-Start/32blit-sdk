#include "source_import.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <limits>
#include <locale>
#include <numeric>
#include <set>
#include <sstream>
#include <tuple>

namespace sdk::model_import {
  namespace {
    struct Corner { int position=-1, uv=-1, normal=-1; };
    struct Face {
      std::vector<Corner> corners;
      std::vector<std::array<size_t,3>> triangles;
      Vec normal;
      uint32_t smoothing=0;
      size_t primitive=0,line=0;
    };
    struct Primitive { std::string name,material; };
    struct Material {
      std::array<int,3> color{{255,255,255}};
      fs::path texture,file;
      size_t line=0;
    };
    struct Model {
      fs::path obj;
      std::vector<Vec> positions,uvs,normals;
      // Empty unless a "v x y z r g b" line appears; then parallel to positions.
      std::vector<Rgb> colors;
      std::vector<Face> faces;
      std::vector<Primitive> primitives;
      std::map<std::string,Material> materials;
      std::vector<ModelImportDiagnostic> diagnostics;
    };

    std::vector<std::string> tokens(std::string_view text, const fs::path &file, size_t line) {
      std::vector<std::string> result;
      std::string token;
      bool quoted=false,started=false;
      char quote=0;
      for(char c : text) {
        if(!quoted && c == '#') break;
        if(c == '\"' || c == '\'') {
          if(!quoted) { quoted=true; quote=c; started=true; continue; }
          if(c == quote) { quoted=false; continue; }
        }
        if(!quoted && (c == ' ' || c == '\t' || c == '\r')) {
          if(started) { result.push_back(std::move(token)); token.clear(); started=false; }
        } else { token += c; started=true; }
      }
      if(quoted) fail(file,line,"Unterminated quoted name/path.");
      if(started) result.push_back(std::move(token));
      return result;
    }
    std::string join(const std::vector<std::string> &parts, size_t start=1) {
      std::string result;
      for(size_t i=start;i<parts.size();++i) { if(i!=start) result+=' '; result+=parts[i]; }
      return result;
    }
    double number(const std::string &text, const fs::path &file, size_t line) {
      std::istringstream in(text);
      in.imbue(std::locale::classic());
      double result;
      if(!(in >> result) || !in.eof() || !std::isfinite(result)) fail(file,line,"Expected a finite scalar number, got '"+text+"'.");
      return result;
    }
    int64_t integer(std::string_view text, const fs::path &file, size_t line) {
      int64_t value=0;
      if(!text.empty() && text.front()=='+') text.remove_prefix(1);
      const auto parsed = std::from_chars(text.data(),text.data()+text.size(),value);
      if(parsed.ec != std::errc{} || parsed.ptr != text.data()+text.size() || text.empty())
        fail(file,line,"Expected an integer index/group, got '"+std::string(text)+"'.");
      return value;
    }
    int index(std::string_view text, size_t count, const fs::path &file, size_t line) {
      const auto value = integer(text,file,line);
      if(value == 0 || value > static_cast<int64_t>(count) || value < -static_cast<int64_t>(count))
        fail(file,line,"OBJ index '"+std::string(text)+"' is zero or outside the currently defined attributes.");
      return static_cast<int>(value > 0 ? value-1 : static_cast<int64_t>(count)+value);
    }
    Corner corner(const std::string &text, const Model &model, size_t line) {
      Corner value;
      const auto first=text.find('/'),second=first==text.npos?text.npos:text.find('/',first+1);
      value.position=index(std::string_view(text).substr(0,first),model.positions.size(),model.obj,line);
      if(first!=text.npos) {
        const auto uv=std::string_view(text).substr(first+1,second==text.npos?text.npos:second-first-1);
        if(!uv.empty()) value.uv=index(uv,model.uvs.size(),model.obj,line);
        else if(second==text.npos) fail(model.obj,line,"Incomplete face corner; use v, v/vt, v//vn or v/vt/vn.");
      }
      if(second!=text.npos) value.normal=index(std::string_view(text).substr(second+1),model.normals.size(),model.obj,line);
      return value;
    }
    template<class Fn> void lines(const std::string &bytes, const fs::path &file, Fn fn) {
      std::string logical;
      size_t line=0,start=0,offset=0;
      bool continuing=false;
      while(offset<bytes.size()) {
        const auto end=bytes.find('\n',offset);
        auto text=std::string_view(bytes).substr(offset,end==bytes.npos?bytes.npos:end-offset);
        offset=end==bytes.npos?bytes.size():end+1;
        ++line;
        if(line==1 && text.size()>=3 && static_cast<unsigned char>(text[0])==0xef &&
           static_cast<unsigned char>(text[1])==0xbb && static_cast<unsigned char>(text[2])==0xbf) text.remove_prefix(3);
        if(!continuing) start=line;
        if(!text.empty() && text.back()=='\r') text.remove_suffix(1);
        const bool continued=!text.empty() && text.back()=='\\';
        if(continued) {
          text.remove_suffix(1); logical.append(text); logical+=' '; continuing=true; continue;
        }
        if(continuing) logical.append(text);
        const auto parts=tokens(continuing?std::string_view(logical):text,file,start);
        if(!parts.empty()) fn(parts,start);
        logical.clear(); continuing=false;
      }
      if(continuing) fail(file,start,"Unterminated line continuation.");
    }
    void read_mtl(Model &model, SourceFiles &files, const fs::path &file) {
      Material *current=nullptr;
      lines(*files.read(file),file,[&](const std::vector<std::string> &p,size_t line) {
        const auto &op=p[0];
        if(op=="newmtl") {
          if(p.size()<2) fail(file,line,"newmtl requires a material name.");
          const auto name=join(p);
          const auto inserted=model.materials.emplace(name,Material{});
          if(!inserted.second) fail(file,line,"Duplicate material name '"+name+"'; make names unique across MTL files.");
          current=&inserted.first->second;
          current->file=file; current->line=line;
          return;
        }
        if(!current) fail(file,line,"Material property appears before newmtl.");
        if(op=="Kd") {
          if(p.size()!=4) fail(file,line,"Only RGB Kd is supported; spectral/XYZ colors are unsupported.");
          for(size_t i=0;i<3;++i) {
            const double v=number(p[i+1],file,line);
            if(v<0 || v>1) fail(file,line,"Kd channels must be within 0..1.");
            current->color[i]=static_cast<int>(std::lround(v*255));
          }
        } else if(op=="map_Kd") {
          if(p.size()!=2 || p[1].empty() || p[1][0]=='-')
            fail(file,line,"map_Kd requires one relative texture path (quote spaces); map options/transforms are unsupported.");
          if(!current->texture.empty()) fail(file,line,"Duplicate map_Kd texture assignment.");
          current->texture=files.dependency(file,p[1],line);
          current->line=line;
          const auto ext=lower_extension(current->texture);
          if(ext!=".png" && ext!=".jpg" && ext!=".jpeg") fail(file,line,"Diffuse texture must be PNG or JPEG; convert the image explicitly.");
        } else if(op=="d" || op=="Tr") {
          if(p.size()!=2) fail(file,line,"Transparency options/halo are unsupported; only opaque materials are supported.");
          const double value=number(p[1],file,line);
          if(value!=(op=="d"?1.0:0.0)) fail(file,line,"Transparent MTL materials are unsupported; use an opaque source material.");
        } else if(op=="Ka" || op=="Ks" || op=="Ke" || op=="Tf") {
          if(p.size()!=4) fail(file,line,"Only RGB material coefficients are recognized.");
          bool nonzero=false;
          for(size_t i=1;i<4;++i) nonzero=number(p[i],file,line)!=0 || nonzero;
          if(nonzero) model.diagnostics.push_back({file,line,op+" is not rendered: the imported material uses opaque diffuse Kd only."});
        } else if(op=="Ns" || op=="Ni" || op=="illum") {
          if(p.size()!=2) fail(file,line,op+" requires one scalar.");
          const double value=number(p[1],file,line);
          if(op=="illum" && (value<0 || value>2 || std::floor(value)!=value))
            fail(file,line,"Reflective/refractive illumination models are unsupported (only opaque diffuse import).");
          model.diagnostics.push_back({file,line,op+" is not rendered: the imported material uses opaque diffuse Kd only."});
        } else {
          fail(file,line,"Unsupported MTL feature '"+op+"'. Bump, normal, specular, alpha and reflection maps are not supported.");
        }
      });
    }

    struct Point { double x,y; };
    double orient(Point a,Point b,Point c) { return (b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x); }
    bool on_segment(Point a,Point b,Point p,double epsilon) {
      return std::abs(orient(a,b,p))<=epsilon && p.x>=std::min(a.x,b.x)-epsilon &&
             p.x<=std::max(a.x,b.x)+epsilon && p.y>=std::min(a.y,b.y)-epsilon && p.y<=std::max(a.y,b.y)+epsilon;
    }
    bool intersects(Point a,Point b,Point c,Point d,double epsilon) {
      const double ab_c=orient(a,b,c),ab_d=orient(a,b,d),cd_a=orient(c,d,a),cd_b=orient(c,d,b);
      if(((ab_c>epsilon && ab_d<-epsilon)||(ab_c<-epsilon && ab_d>epsilon)) &&
         ((cd_a>epsilon && cd_b<-epsilon)||(cd_a<-epsilon && cd_b>epsilon))) return true;
      return on_segment(a,b,c,epsilon)||on_segment(a,b,d,epsilon)||on_segment(c,d,a,epsilon)||on_segment(c,d,b,epsilon);
    }
    void triangulate(Model &model,Face &face) {
      const size_t count=face.corners.size();
      // The parser reserves the full triangle budget before reaching this work.
      const Vec origin=model.positions[face.corners[0].position];
      Vec normal{};
      double extent=0;
      for(size_t i=0;i<count;++i) {
        const Vec a=model.positions[face.corners[i].position]-origin;
        const Vec b=model.positions[face.corners[(i+1)%count].position]-origin;
        normal=normal+cross(a,b); extent=std::max(extent,length(a));
        if(length(a-b)<=1e-12) fail(model.obj,face.line,"Polygon has repeated adjacent vertices.");
      }
      face.normal=unit(normal,model.obj,face.line);
      if(extent==0) fail(model.obj,face.line,"Polygon has no area.");
      std::vector<Point> projected;
      const double ax=std::abs(face.normal.x),ay=std::abs(face.normal.y),az=std::abs(face.normal.z);
      for(const auto &corner : face.corners) {
        const Vec v=model.positions[corner.position]-origin;
        if(std::abs(dot(v,face.normal))>std::max(1e-7,extent*1e-5))
          fail(model.obj,face.line,"Non-planar polygon is ambiguous; triangulate it in the source tool.");
        projected.push_back(ax>=ay && ax>=az?Point{v.y,v.z}:ay>=az?Point{v.z,v.x}:Point{v.x,v.y});
      }
      const double epsilon=std::max(1e-24,extent*extent*1e-12);
      double area=0;
      for(size_t i=0;i<count;++i) {
        const auto a=projected[i],b=projected[(i+1)%count];
        area+=a.x*b.y-a.y*b.x;
        for(size_t j=i+1;j<count;++j) {
          if(j==(i+1)%count || (j+1)%count==i) continue;
          if(intersects(a,b,projected[j],projected[(j+1)%count],epsilon))
            fail(model.obj,face.line,"Self-intersecting/repeated polygon boundary is unsupported; repair the face.");
        }
      }
      const double sign=area>0?1:-1;
      std::vector<size_t> remaining(count);
      std::iota(remaining.begin(),remaining.end(),0);
      while(remaining.size()>3) {
        bool found=false;
        for(size_t i=0;i<remaining.size();++i) {
          const size_t a=remaining[(i+remaining.size()-1)%remaining.size()],b=remaining[i],c=remaining[(i+1)%remaining.size()];
          if(orient(projected[a],projected[b],projected[c])*sign<=epsilon) continue;
          bool occupied=false;
          for(const auto p : remaining) {
            if(p==a || p==b || p==c) continue;
            if(orient(projected[a],projected[b],projected[p])*sign>=-epsilon &&
               orient(projected[b],projected[c],projected[p])*sign>=-epsilon &&
               orient(projected[c],projected[a],projected[p])*sign>=-epsilon) { occupied=true; break; }
          }
          if(occupied) continue;
          face.triangles.push_back({a,b,c});
          remaining.erase(remaining.begin()+static_cast<std::ptrdiff_t>(i)); found=true; break;
        }
        if(!found) fail(model.obj,face.line,"Polygon cannot be triangulated without degenerate triangles; repair/triangulate it explicitly.");
      }
      if(orient(projected[remaining[0]],projected[remaining[1]],projected[remaining[2]])*sign<=epsilon)
        fail(model.obj,face.line,"Polygon triangulation ends in a degenerate triangle.");
      face.triangles.push_back({remaining[0],remaining[1],remaining[2]});
    }
    Model parse(SourceFiles &files) {
      Model model;
      model.obj=files.model();
      const auto &bytes=*files.read(model.obj);
      std::string object,group,material;
      uint32_t smoothing=0;
      std::set<fs::path> libraries;
      size_t remaining_indices=196605;
      lines(bytes,model.obj,[&](const std::vector<std::string> &p,size_t line) {
        const auto &op=p[0];
        if(op=="v" || op=="vt" || op=="vn") {
          // "v x y z r g b" is the common vertex-colour extension (channels 0..1).
          const bool colored=op=="v" && p.size()==7;
          const size_t minimum=op=="vt"?2:4,maximum=op=="vn"?4:op=="vt"?4:5;
          if(!colored && (p.size()<minimum || p.size()>maximum))
            fail(model.obj,line,"Unsupported "+op+" attribute count; use v x y z [w], v x y z r g b, vt u [v] or vn x y z.");
          Vec value{number(p[1],model.obj,line),p.size()>2?number(p[2],model.obj,line):0,p.size()>3?number(p[3],model.obj,line):0};
          if(op=="v" && p.size()==5 && number(p[4],model.obj,line)!=1) fail(model.obj,line,"Homogeneous vertex weights other than 1 are unsupported.");
          if(op=="vt" && p.size()==4 && value.z!=0) fail(model.obj,line,"3D texture coordinates are unsupported; use UV coordinates.");
          if(op=="vn") model.normals.push_back(unit(value,model.obj,line));
          else {
            if(std::abs(value.x)>1e6 || std::abs(value.y)>1e6 || std::abs(value.z)>1e6)
              fail(model.obj,line,"Position/UV magnitude exceeds the supported 1e6 bound.");
            if(op=="vt") { value.y=1-value.y; model.uvs.push_back(value); }
            else model.positions.push_back(value);
          }
          if(op=="v" && (colored || !model.colors.empty())) {
            // Uncoloured vertices are white, so a partly coloured file stays well-defined.
            model.colors.resize(model.positions.size()-1,Rgb{{255,255,255}});
            Rgb color{{255,255,255}};
            if(colored) for(size_t i=0;i<3;++i) {
              const double channel=number(p[4+i],model.obj,line);
              if(channel<0 || channel>1) fail(model.obj,line,"Vertex color channels must be within 0..1.");
              color[i]=uint8_t(std::lround(channel*255));
            }
            model.colors.push_back(color);
          }
        } else if(op=="f") {
          if(p.size()<4) fail(model.obj,line,"Faces require at least three corners.");
          const size_t corners=p.size()-1;
          if(corners>4096) fail(model.obj,line,"Polygon exceeds 4096 corners; triangulate it in the source tool.");
          if(corners-2>remaining_indices/3)
            fail(model.obj,line,"Mesh exceeds 196605 triangle indices; face workload rejected before triangulation.");
          remaining_indices-=3*(corners-2);
          const auto name="o:"+object+" | g:"+group;
          if(model.primitives.empty() || model.primitives.back().name!=name || model.primitives.back().material!=material) {
            if(model.primitives.size()==64) fail(model.obj,line,"Mesh exceeds 64 object/group/material primitive runs; combine source runs explicitly.");
            model.primitives.push_back({name,material});
          }
          Face face;
          face.smoothing=smoothing; face.primitive=model.primitives.size()-1; face.line=line;
          face.corners.reserve(corners);
          face.triangles.reserve(corners-2);
          for(size_t i=1;i<p.size();++i) face.corners.push_back(corner(p[i],model,line));
          triangulate(model,face);
          model.faces.push_back(std::move(face));
        } else if(op=="o") object=join(p);
        else if(op=="g") group=join(p);
        else if(op=="usemtl") { if(p.size()<2) fail(model.obj,line,"usemtl requires a name."); material=join(p); }
        else if(op=="mtllib") {
          if(p.size()<2) fail(model.obj,line,"mtllib requires a relative MTL filename.");
          for(size_t i=1;i<p.size();++i) {
            const auto file=files.dependency(model.obj,p[i],line);
            if(libraries.insert(file).second) read_mtl(model,files,file);
          }
        } else if(op=="s") {
          if(p.size()!=2) fail(model.obj,line,"s requires off, 0 or a positive smoothing group number.");
          if(p[1]=="off" || p[1]=="0") smoothing=0;
          else {
            const auto value=integer(p[1],model.obj,line);
            if(value<=0 || value>std::numeric_limits<uint32_t>::max()) fail(model.obj,line,"Invalid smoothing group number.");
            smoothing=static_cast<uint32_t>(value);
          }
        } else fail(model.obj,line,"Unsupported OBJ feature '"+op+"'. Only static polygon meshes with v/vt/vn, o/g, s and MTL assignments are supported.");
      });
      if(model.faces.empty()) fail(model.obj,0,"OBJ contains no polygon geometry.");
      if(!model.colors.empty()) model.colors.resize(model.positions.size(),Rgb{{255,255,255}});
      for(const auto &face : model.faces) {
        const auto &name=model.primitives[face.primitive].material;
        if(name.empty()) continue;
        const auto found=model.materials.find(name);
        if(found==model.materials.end()) fail(model.obj,face.line,"usemtl references undefined material '"+name+"'.");
        if(!found->second.texture.empty())
          for(const auto &corner : face.corners)
            if(corner.uv<0) fail(model.obj,face.line,"Textured face has missing vt indices; author UVs before importing.");
      }
      return model;
    }
  }

  SourceMesh read_obj(SourceFiles &files) {
    auto model=parse(files);
    SourceMesh mesh;
    mesh.diagnostics=std::move(model.diagnostics);
    std::map<std::string,int> materials;
    std::map<fs::path,int> textures;
    for(const auto &[name,material] : model.materials) {
      SourceMaterial converted{material.color,-1,material.file,material.line};
      if(!material.texture.empty()) {
        auto found=textures.find(material.texture);
        if(found==textures.end()) {
          found=textures.emplace(material.texture,int(mesh.textures.size())).first;
          mesh.textures.push_back({files.read(material.texture),lower_extension(material.texture),material.texture.u8string()});
        }
        converted.texture=found->second;
      }
      materials.emplace(name,int(mesh.materials.size()));
      mesh.materials.push_back(converted);
    }
    for(const auto &primitive : model.primitives)
      mesh.slots.push_back({primitive.name,primitive.material.empty()?-1:materials.at(primitive.material)});
    // Smoothing groups weight each face normal by its corner angle.
    std::map<std::pair<int,uint32_t>,Vec> smoothed;
    for(const auto &face : model.faces) {
      if(!face.smoothing) continue;
      for(size_t i=0;i<face.corners.size();++i) {
        const Vec position=model.positions[face.corners[i].position];
        const Vec before=unit(model.positions[face.corners[(i+face.corners.size()-1)%face.corners.size()].position]-position,model.obj,face.line);
        const Vec after=unit(model.positions[face.corners[(i+1)%face.corners.size()].position]-position,model.obj,face.line);
        double angle=std::acos(std::max(-1.0,std::min(1.0,dot(before,after))));
        if(dot(cross(before,after),face.normal)>0) angle=6.2831853071795864769-angle;
        auto &normal=smoothed[{face.corners[i].position,face.smoothing}];
        normal=normal+face.normal*angle;
      }
    }
    using Key=std::tuple<int,int,int,uint32_t,size_t>;
    std::map<Key,uint32_t> unique;
    for(size_t f=0;f<model.faces.size();++f) {
      const auto &face=model.faces[f];
      for(const auto &triangle : face.triangles) {
        SourceTriangle converted;
        converted.slot=uint32_t(face.primitive); converted.line=face.line;
        for(size_t corner=0;corner<3;++corner) {
          const auto &c=face.corners[triangle[corner]];
          const Key key{c.position,c.uv,c.normal,c.normal<0?face.smoothing:0,c.normal<0 && !face.smoothing?f:0};
          auto found=unique.find(key);
          if(found==unique.end()) {
            found=unique.emplace(key,uint32_t(mesh.positions.size())).first;
            mesh.positions.push_back(model.positions[c.position]);
            mesh.uvs.push_back(c.uv>=0?model.uvs[c.uv]:Vec{});
            mesh.normals.push_back(c.normal>=0?model.normals[c.normal]:face.smoothing?unit(smoothed.at({c.position,face.smoothing}),model.obj,face.line):face.normal);
            if(!model.colors.empty()) mesh.colors.push_back(model.colors[c.position]);
          }
          converted.corners[corner]=found->second;
        }
        mesh.triangles.push_back(converted);
      }
    }
    return mesh;
  }
}
