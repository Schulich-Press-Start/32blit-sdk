#include "model_import.hpp"
#include "source_import.hpp"
#include "project_assets.hpp"
#include "project_path.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cerrno>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <cstdio>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winternl.h>
#include <sddl.h>
#include <aclapi.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace sdk::model_import {
  constexpr size_t file_limit = ProjectAssets::asset_limit;

  void fail(const fs::path &file, size_t line, const std::string &message) {
    throw ImportFailure(file, line, message);
  }
  fs::path relative_path(std::string_view text, const fs::path &file, size_t line) {
    if(text.empty() || text.find_first_of(":\\") != text.npos ||
       std::any_of(text.begin(), text.end(), [](unsigned char c) { return c < 32 || c == 127; }))
      fail(file, line, "Expected a safe relative path using /, with no control characters or drive prefix.");
    const auto path = fs::u8path(text);
    if(path.has_root_path()) fail(file, line, "Absolute dependency/output paths are unsupported; use relative paths.");
    for(const auto &part : path) {
      if(part == "..") fail(file, line, "Dependency/output paths cannot contain '..'.");
      const auto name = part.u8string();
      if(part != "." && !name.empty() && (name.back() == '.' || name.back() == ' '))
        fail(file, line, "Path components cannot end in a dot or space.");
      if(name.find_first_of("<>\"|?*") != name.npos)
        fail(file, line, "Path contains characters unsupported on Windows.");
      auto device=name.substr(0,name.find('.'));
      std::transform(device.begin(),device.end(),device.begin(),[](unsigned char c){return char(std::toupper(c));});
      if(device=="CON" || device=="PRN" || device=="AUX" || device=="NUL" ||
         (device.size()==4 && (device.compare(0,3,"COM")==0 || device.compare(0,3,"LPT")==0) && device[3]>='1' && device[3]<='9'))
        fail(file,line,"Windows device names cannot be used as source/output path components.");
    }
    const auto normal = path.lexically_normal();
    if(normal == "." || !normal.has_filename()) fail(file, line, "Expected a file path, not a directory.");
    return normal;
  }
  Vec unit(Vec v, const fs::path &file, size_t line) {
    const auto scale=std::max({std::abs(v.x),std::abs(v.y),std::abs(v.z)});
    if(!std::isfinite(scale) || scale==0) fail(file,line,"Degenerate geometry or zero/cancelling normal; repair the source mesh.");
    const Vec scaled{v.x/scale,v.y/scale,v.z/scale};
    return scaled*(1/length(scaled));
  }
  std::string lower_extension(const fs::path &path) {
    auto extension=path.extension().u8string();
    std::transform(extension.begin(),extension.end(),extension.begin(),[](unsigned char c){return char(std::tolower(c));});
    return extension;
  }
  Placement placement(const ModelImportTransform &transform,const fs::path &file) {
    if(!std::isfinite(transform.scale) || transform.scale<=0 || transform.scale>1e6)
      fail(file,0,"Import scale must be finite, greater than zero and at most 1000000.");
    if(size_t(transform.up)>=axis_names.size() || size_t(transform.forward)>=axis_names.size() ||
       size_t(transform.up)/2==size_t(transform.forward)/2)
      fail(file,0,"Import up and forward must be two different source axes (X, Y or Z).");
    const auto up=axis_vector(transform.up),forward=axis_vector(transform.forward);
    // Right-handed: +X is up x forward.
    const std::array<int,3> right{{up[1]*forward[2]-up[2]*forward[1],up[2]*forward[0]-up[0]*forward[2],up[0]*forward[1]-up[1]*forward[0]}};
    const std::array<std::array<int,3>,3> rows{{right,up,forward}};
    Placement result;
    result.scale=transform.scale;
    for(size_t row=0;row<3;++row)
      for(int column=0;column<3;++column)
        if(rows[row][size_t(column)]) { result.index[row]=column; result.sign[row]=rows[row][size_t(column)]; }
    return result;
  }
  bool matrix_inverse(const Matrix3x4 &m,Matrix3x4 &out) {
    for(const double value : m) if(!std::isfinite(value)) return false;
    const double c00=m[5]*m[10]-m[6]*m[9],c01=m[6]*m[8]-m[4]*m[10],c02=m[4]*m[9]-m[5]*m[8];
    const double det=m[0]*c00+m[1]*c01+m[2]*c02;
    if(!std::isfinite(det) || !(std::fabs(det)>1e-12)) return false;
    const double inv=1.0/det;
    out[0]=c00*inv;
    out[1]=(m[2]*m[9]-m[1]*m[10])*inv;
    out[2]=(m[1]*m[6]-m[2]*m[5])*inv;
    out[4]=c01*inv;
    out[5]=(m[0]*m[10]-m[2]*m[8])*inv;
    out[6]=(m[2]*m[4]-m[0]*m[6])*inv;
    out[8]=c02*inv;
    out[9]=(m[1]*m[8]-m[0]*m[9])*inv;
    out[10]=(m[0]*m[5]-m[1]*m[4])*inv;
    out[3]=-(out[0]*m[3]+out[1]*m[7]+out[2]*m[11]);
    out[7]=-(out[4]*m[3]+out[5]*m[7]+out[6]*m[11]);
    out[11]=-(out[8]*m[3]+out[9]*m[7]+out[10]*m[11]);
    for(const double value : out) if(!std::isfinite(value)) return false;
    return true;
  }
  // Mirrors affine3d_to_trs() in libs/three_d/affine_3d.hpp so every decomposed bone pose
  // passes ProjectAssets::check_skeleton3d()/check_animation3d() without loss.
  bool matrix_pose(const Matrix3x4 &m,std::array<double,10> &pose) {
    for(const double value : m) if(!std::isfinite(value)) return false;
    if(std::fabs(m[3])>1e6 || std::fabs(m[7])>1e6 || std::fabs(m[11])>1e6) return false;
    const double sx=std::sqrt(m[0]*m[0]+m[4]*m[4]+m[8]*m[8]);
    const double sy=std::sqrt(m[1]*m[1]+m[5]*m[5]+m[9]*m[9]);
    const double sz=std::sqrt(m[2]*m[2]+m[6]*m[6]+m[10]*m[10]);
    if(!(sx>1e-7) || !(sy>1e-7) || !(sz>1e-7)) return false;
    const double r00=m[0]/sx,r01=m[1]/sy,r02=m[2]/sz;
    const double r10=m[4]/sx,r11=m[5]/sy,r12=m[6]/sz;
    const double r20=m[8]/sx,r21=m[9]/sy,r22=m[10]/sz;
    // Reject shear and reflection: columns must be mutually orthogonal and right-handed.
    const double d01=r00*r01+r10*r11+r20*r21;
    const double d02=r00*r02+r10*r12+r20*r22;
    const double d12=r01*r02+r11*r12+r21*r22;
    const double det=r00*(r11*r22-r12*r21)-r01*(r10*r22-r12*r20)+r02*(r10*r21-r11*r20);
    if(std::fabs(d01)>1e-3 || std::fabs(d02)>1e-3 || std::fabs(d12)>1e-3 || det<0.999) return false;
    double qx=0,qy=0,qz=0,qw=1;
    const double trace=r00+r11+r22;
    if(trace>0) {
      const double s=std::sqrt(trace+1.0)*2.0;
      qw=0.25*s; qx=(r21-r12)/s; qy=(r02-r20)/s; qz=(r10-r01)/s;
    } else if(r00>r11 && r00>r22) {
      const double s=std::sqrt(1.0+r00-r11-r22)*2.0;
      qw=(r21-r12)/s; qx=0.25*s; qy=(r01+r10)/s; qz=(r02+r20)/s;
    } else if(r11>r22) {
      const double s=std::sqrt(1.0+r11-r00-r22)*2.0;
      qw=(r02-r20)/s; qx=(r01+r10)/s; qy=0.25*s; qz=(r12+r21)/s;
    } else {
      const double s=std::sqrt(1.0+r22-r00-r11)*2.0;
      qw=(r10-r01)/s; qx=(r02+r20)/s; qy=(r12+r21)/s; qz=0.25*s;
    }
    const double norm=std::sqrt(qx*qx+qy*qy+qz*qz+qw*qw);
    if(!std::isfinite(norm) || !(norm>0)) return false;
    pose={m[3],m[7],m[11],qx/norm,qy/norm,qz/norm,qw/norm,sx,sy,sz};
    return true;
  }
  namespace {
    std::string read_file(const fs::path &file) {
      if(!fs::is_regular_file(file)) fail(file, 0, "Source/output is missing or is not a regular file.");
      std::ifstream input(file, std::ios::binary | std::ios::ate);
      const auto length = static_cast<std::streamoff>(input.tellg());
      if(length < 0 || static_cast<uintmax_t>(length) > file_limit)
        fail(file, 0, "Cannot read file, or it exceeds the 16 MiB asset limit.");
      std::string bytes(static_cast<size_t>(length), '\0');
      if(!input.seekg(0).read(bytes.data(), length)) fail(file, 0, "Cannot read the complete file.");
      return bytes;
    }
  }

  SourceFiles::SourceFiles(const fs::path &model) {
    if(fs::is_symlink(fs::symlink_status(model))) fail(model,0,"Choose the regular model source file rather than a symbolic link.");
    model_=fs::canonical(model); root_=model_.parent_path();
  }
  const std::shared_ptr<const std::string> &SourceFiles::read(const fs::path &file) {
    const auto canonical=fs::canonical(file);
    if(!path_inside(root_,canonical)) fail(file,0,"Dependency resolves outside the model source directory.");
    auto found=files_.find(canonical);
    if(found==files_.end()) found=files_.emplace(canonical,std::make_shared<const std::string>(read_file(canonical))).first;
    return found->second;
  }
  fs::path SourceFiles::dependency(const fs::path &owner, std::string_view text, size_t line) {
    const auto path=owner.parent_path()/relative_path(text,owner,line);
    for(auto component=path;component!=root_ && !component.empty();component=component.parent_path())
      if(fs::is_symlink(fs::symlink_status(component))) fail(owner,line,"Symbolic-link dependencies cannot be snapshotted safely; use regular source files.");
    if(!fs::is_regular_file(path)) fail(owner,line,"Missing dependency: "+path.u8string());
    const auto canonical=fs::canonical(path);
    if(!path_inside(root_,canonical)) fail(owner,line,"Dependency escapes the model source directory.");
    read(canonical);
    return canonical;
  }
}

namespace sdk {
  namespace {
    using namespace model_import;
    using Json = nlohmann::json;
    struct IncompleteMove : std::runtime_error { using std::runtime_error::runtime_error; };
    constexpr std::string_view mesh_suffix = ".mesh.json";

    bool ends_with(std::string_view value, std::string_view suffix) {
      return value.size() >= suffix.size() && value.substr(value.size() - suffix.size()) == suffix;
    }
    fs::path project_file(const fs::path &root, std::string_view relative) {
      const auto path = root / relative_path(relative);
      if(!path_inside(root, fs::weakly_canonical(path))) fail(path, 0, "Path escapes the project through a link.");
      for(auto parent = path; parent != root && !parent.empty(); parent = parent.parent_path()) {
        const auto status = fs::symlink_status(parent);
        if(fs::is_symlink(status)) fail(parent, 0, "Import destinations must not be symbolic links.");
      }
      const auto status = fs::symlink_status(path);
      if(fs::exists(status) && !fs::is_regular_file(status)) fail(path, 0, "Expected a regular file, not a directory or link.");
      return path;
    }
    // Provenance is committed with the project, so it never records a host path:
    // a source inside the project is named by its project-relative path, and one
    // outside it only by its path below the model's own folder.
    std::string portable_source(const fs::path &root,const fs::path &package,const fs::path &canonical) {
      if(path_inside(root,canonical)) return canonical.lexically_relative(root).generic_u8string();
      return canonical.lexically_relative(package).generic_u8string();
    }

    // SHA-256 detects edited output bytes. Ownership requires a separately keyed
    // HMAC over the canonical provenance, not a project-controlled checksum.
    std::string hash_bytes(std::string_view bytes) {
      constexpr std::array<uint32_t, 64> constants{{
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2}};
      std::array<uint32_t, 8> state{{0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
                                     0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19}};
      const auto rotate = [](uint32_t v, unsigned n) { return (v >> n) | (v << (32 - n)); };
      const size_t padded_size = ((bytes.size() + 9 + 63) / 64) * 64;
      for(size_t block = 0; block < padded_size; block += 64) {
        std::array<uint32_t, 64> words{};
        for(size_t j = 0; j < 64; ++j) {
          const size_t at = block + j;
          uint8_t byte = 0;
          if(at < bytes.size()) byte = static_cast<uint8_t>(bytes[at]);
          else if(at == bytes.size()) byte = 0x80;
          else if(at >= padded_size - 8) byte = static_cast<uint8_t>((uint64_t(bytes.size()) * 8) >> ((padded_size - 1 - at) * 8));
          words[j / 4] |= uint32_t(byte) << (24 - (j % 4) * 8);
        }
        for(size_t j = 16; j < 64; ++j) {
          const uint32_t a = words[j - 15], b = words[j - 2];
          words[j] = words[j - 16] + (rotate(a,7) ^ rotate(a,18) ^ (a >> 3)) + words[j - 7] +
                     (rotate(b,17) ^ rotate(b,19) ^ (b >> 10));
        }
        auto a=state[0],b=state[1],c=state[2],d=state[3],e=state[4],f=state[5],g=state[6],h=state[7];
        for(size_t j = 0; j < 64; ++j) {
          const auto t1 = h + (rotate(e,6)^rotate(e,11)^rotate(e,25)) + ((e&f)^((~e)&g)) + constants[j] + words[j];
          const auto t2 = (rotate(a,2)^rotate(a,13)^rotate(a,22)) + ((a&b)^(a&c)^(b&c));
          h=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
        }
        state[0]+=a; state[1]+=b; state[2]+=c; state[3]+=d;
        state[4]+=e; state[5]+=f; state[6]+=g; state[7]+=h;
      }
      std::ostringstream out;
      out << std::hex << std::setfill('0');
      for(const auto value : state) out << std::setw(8) << value;
      return out.str();
    }

    std::string digest_binary(std::string_view hex) {
      std::string result(32,'\0');
      const auto nibble=[](char c) { return c<='9'?c-'0':c-'a'+10; };
      for(size_t i=0;i<result.size();++i) result[i]=char((nibble(hex[2*i])<<4)|nibble(hex[2*i+1]));
      return result;
    }
    std::string authenticate(std::string_view key,const Json &provenance) {
      std::string inner(64,char(0x36)),outer(64,char(0x5c));
      for(size_t i=0;i<key.size();++i) { inner[i]^=key[i]; outer[i]^=key[i]; }
      inner+=provenance.dump();
      outer+=digest_binary(hash_bytes(inner));
      return hash_bytes(outer);
    }
    bool same_authentication(std::string_view a,std::string_view b) {
      if(a.size()!=64 || b.size()!=64) return false;
      unsigned difference=0;
      for(size_t i=0;i<a.size();++i) difference|=static_cast<unsigned char>(a[i]^b[i]);
      return difference==0;
    }

    // All destination traversal is no-follow. Each directory stays open for the
    // transaction; Windows denies share-delete, POSIX operations use its dirfd.
    // A pathname containment check alone cannot protect a later filesystem call.
    struct NativeHandle {
#if defined(_WIN32)
      HANDLE value=INVALID_HANDLE_VALUE;
      explicit NativeHandle(HANDLE value=INVALID_HANDLE_VALUE):value(value) {}
      bool valid() const { return value!=INVALID_HANDLE_VALUE; }
      ~NativeHandle() { if(valid()) CloseHandle(value); }
#else
      int value=-1;
      explicit NativeHandle(int value=-1):value(value) {}
      bool valid() const { return value>=0; }
      ~NativeHandle() { if(valid()) ::close(value); }
#endif
      NativeHandle(const NativeHandle &)=delete;
      NativeHandle &operator=(const NativeHandle &)=delete;
      NativeHandle(NativeHandle &&other) noexcept:value(other.value) {
#if defined(_WIN32)
        other.value=INVALID_HANDLE_VALUE;
#else
        other.value=-1;
#endif
      }
    };
#if defined(_WIN32)
    HANDLE open_relative(HANDLE parent,const std::string &name,ACCESS_MASK access,bool directory,bool create=false) {
      // NtCreateFile's OBJECT_ATTRIBUTES.RootDirectory is the Windows openat
      // equivalent. No child operation re-resolves an absolute parent pathname.
      // https://learn.microsoft.com/windows/win32/api/winternl/nf-winternl-ntcreatefile
      static const auto module=GetModuleHandleW(L"ntdll.dll");
      using Create=NTSTATUS (NTAPI *)(PHANDLE,ACCESS_MASK,POBJECT_ATTRIBUTES,PIO_STATUS_BLOCK,PLARGE_INTEGER,ULONG,ULONG,ULONG,ULONG,PVOID,ULONG);
      using Error=ULONG (NTAPI *)(NTSTATUS);
      static const auto open=reinterpret_cast<Create>(module?GetProcAddress(module,"NtCreateFile"):nullptr);
      static const auto error=reinterpret_cast<Error>(module?GetProcAddress(module,"RtlNtStatusToDosError"):nullptr);
      if(!open || !error) {SetLastError(ERROR_CALL_NOT_IMPLEMENTED);return INVALID_HANDLE_VALUE;}
      const auto wide=fs::u8path(name).native();
      const size_t bytes=wide.size()*sizeof(wchar_t);
      if(bytes>std::numeric_limits<USHORT>::max()) {SetLastError(ERROR_FILENAME_EXCED_RANGE);return INVALID_HANDLE_VALUE;}
      UNICODE_STRING text{USHORT(bytes),USHORT(bytes),const_cast<PWSTR>(wide.data())};
      // OBJ_CASE_INSENSITIVE
      OBJECT_ATTRIBUTES attributes{sizeof(OBJECT_ATTRIBUTES),parent,&text,0x40,nullptr,nullptr};
      IO_STATUS_BLOCK status{};
      HANDLE result=INVALID_HANDLE_VALUE;
      constexpr ULONG no_follow=0x00200000,synchronous=0x00000020,directory_file=0x00000001,ordinary_file=0x00000040;
      const auto code=open(&result,access|SYNCHRONIZE,&attributes,&status,nullptr,FILE_ATTRIBUTE_NORMAL,
        // FILE_CREATE / FILE_OPEN
        FILE_SHARE_READ|FILE_SHARE_WRITE|(directory?0:FILE_SHARE_DELETE),create?2:1,
        no_follow|synchronous|(directory?directory_file:ordinary_file),nullptr,0);
      if(code<0) {SetLastError(error(code));return INVALID_HANDLE_VALUE;}
      return result;
    }
#endif
    [[noreturn]] void native_failure(const fs::path &path,const char *operation) {
#if defined(_WIN32)
      const auto code=GetLastError();
#else
      const auto code=errno;
#endif
      throw std::system_error(int(code),std::system_category(),std::string(operation)+": "+path.u8string());
    }
    struct Directory {
      fs::path path;
      std::shared_ptr<Directory> parent;
      std::string name;
      uint64_t volume,index;
      NativeHandle handle;
      Directory(fs::path path,std::shared_ptr<Directory> parent,std::string name,uint64_t volume,uint64_t index,NativeHandle handle)
        :path(std::move(path)),parent(std::move(parent)),name(std::move(name)),volume(volume),index(index),handle(std::move(handle)) {}
      bool same(const Directory &other) const { return volume==other.volume && index==other.index; }
      void validate() const {
        if(!parent) return;
        parent->validate();
#if defined(_WIN32)
        BY_HANDLE_FILE_INFORMATION info{};
        if(!GetFileInformationByHandle(handle.value,&info)) native_failure(path,"Cannot validate pinned destination directory");
        if(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)
          fail(path,0,"Destination parent changed into a reparse point during import; no links will be followed.");
#else
        struct stat current{};
        if(::fstatat(parent->handle.value,name.c_str(),&current,AT_SYMLINK_NOFOLLOW)!=0)
          native_failure(path,"Cannot validate pinned destination directory");
        if(!S_ISDIR(current.st_mode) || volume!=uint64_t(current.st_dev) || index!=uint64_t(current.st_ino))
          fail(path,0,"Destination parent changed during import; no links will be followed. Resolve concurrent changes and retry.");
#endif
      }
    };
    std::shared_ptr<Directory> open_directory(const std::shared_ptr<Directory> &parent,const fs::path &path,const std::string &name,bool removable=false) {
      if(parent) parent->validate();
#if defined(_WIN32)
      const auto access=FILE_LIST_DIRECTORY|FILE_TRAVERSE|FILE_READ_ATTRIBUTES|READ_CONTROL|(removable?DELETE:0);
      NativeHandle handle(parent?open_relative(parent->handle.value,name,access,true):
        CreateFileW(path.c_str(),access,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
      if(!handle.valid()) native_failure(path,"Cannot pin destination directory (resolve locked/concurrent directories)");
      BY_HANDLE_FILE_INFORMATION info{};
      if(!GetFileInformationByHandle(handle.value,&info)) native_failure(path,"Cannot inspect destination directory");
      if(!(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) || (info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT))
        fail(path,0,"Import destination/state directories must not be reparse points or symbolic links.");
      const uint64_t volume=info.dwVolumeSerialNumber,index=(uint64_t(info.nFileIndexHigh)<<32)|info.nFileIndexLow;
#else
      NativeHandle handle(parent?::openat(parent->handle.value,name.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC):
        ::open(path.c_str(),O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC));
      if(!handle.valid()) native_failure(path,"Cannot pin no-follow destination directory");
      (void)removable;
      struct stat info{};
      if(::fstat(handle.value,&info)!=0) native_failure(path,"Cannot inspect pinned directory identity");
      const uint64_t volume=uint64_t(info.st_dev),index=uint64_t(info.st_ino);
#endif
      return std::make_shared<Directory>(path,parent,name,volume,index,std::move(handle));
    }
    bool make_directory(const std::shared_ptr<Directory> &parent,const std::string &name) {
      parent->validate();
      const auto path=parent->path/fs::u8path(name);
#if defined(_WIN32)
      NativeHandle created(open_relative(parent->handle.value,name,FILE_LIST_DIRECTORY|FILE_TRAVERSE|FILE_READ_ATTRIBUTES|READ_CONTROL,true,true));
      if(created.valid()) return true;
      if(GetLastError()!=ERROR_ALREADY_EXISTS && GetLastError()!=ERROR_FILE_EXISTS) native_failure(path,"Cannot create destination directory");
#else
      if(::mkdirat(parent->handle.value,name.c_str(),0700)==0) return true;
      if(errno!=EEXIST) native_failure(path,"Cannot create destination directory");
#endif
      return false;
    }
    struct PinnedFile {
      std::shared_ptr<Directory> parent;
      std::string name;
      NativeHandle handle;
      fs::path path() const { return parent->path/fs::u8path(name); }
      PinnedFile(std::shared_ptr<Directory> parent,std::string name,NativeHandle handle)
        :parent(std::move(parent)),name(std::move(name)),handle(std::move(handle)) {}
      void validate() const {
        parent->validate();
#if !defined(_WIN32)
        struct stat pinned{},current{};
        if(::fstat(handle.value,&pinned)!=0 || ::fstatat(parent->handle.value,name.c_str(),&current,AT_SYMLINK_NOFOLLOW)!=0)
          native_failure(path(),"Cannot validate pinned file");
        if(!S_ISREG(current.st_mode) || pinned.st_dev!=current.st_dev || pinned.st_ino!=current.st_ino)
          fail(path(),0,"File was replaced during import; resolve concurrent changes before retrying.");
#endif
      }
      std::string read() const {
#if defined(_WIN32)
        LARGE_INTEGER length{},zero{};
        if(!GetFileSizeEx(handle.value,&length) || length.QuadPart<0 || uint64_t(length.QuadPart)>file_limit)
          fail(path(),0,"Cannot read pinned file, or it exceeds the 16 MiB asset limit.");
        if(!SetFilePointerEx(handle.value,zero,nullptr,FILE_BEGIN)) native_failure(path(),"Cannot seek pinned file");
        std::string bytes(size_t(length.QuadPart),'\0');
        DWORD count=0;
        if(!ReadFile(handle.value,bytes.data(),DWORD(bytes.size()),&count,nullptr) || count!=bytes.size())
          native_failure(path(),"Cannot read complete pinned file");
#else
        struct stat info{};
        if(::fstat(handle.value,&info)!=0 || info.st_size<0 || uint64_t(info.st_size)>file_limit)
          fail(path(),0,"Cannot read pinned file, or it exceeds the 16 MiB asset limit.");
        std::string bytes(size_t(info.st_size),'\0');
        size_t offset=0;
        while(offset<bytes.size()) {
          const auto count=::pread(handle.value,bytes.data()+offset,bytes.size()-offset,off_t(offset));
          if(count<0 && errno==EINTR) continue;
          if(count<=0) fail(path(),0,"Cannot read complete pinned file.");
          offset+=size_t(count);
        }
#endif
        return bytes;
      }
    };
    std::unique_ptr<PinnedFile> open_file(const std::shared_ptr<Directory> &parent,const std::string &name,bool create=false,bool movable=true,bool private_create=false) {
      parent->validate();
      const auto path=parent->path/fs::u8path(name);
#if defined(_WIN32)
      NativeHandle handle(open_relative(parent->handle.value,name,
        GENERIC_READ|(create?GENERIC_WRITE:0)|(movable?DELETE:0)|(private_create?WRITE_DAC|WRITE_OWNER:0),false,create));
      if(!handle.valid()) {
        if(!create && (GetLastError()==ERROR_FILE_NOT_FOUND || GetLastError()==ERROR_PATH_NOT_FOUND)) return {};
        native_failure(path,create?"Cannot create file without overwriting":"Cannot open pinned file");
      }
      BY_HANDLE_FILE_INFORMATION info{};
      if(!GetFileInformationByHandle(handle.value,&info)) native_failure(path,"Cannot inspect pinned file");
      if(GetFileType(handle.value)!=FILE_TYPE_DISK || (info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))
        fail(path,0,"Import files must be regular files, not directories or links.");
#else
      NativeHandle handle(::openat(parent->handle.value,name.c_str(),(create?O_RDWR|O_CREAT|O_EXCL:O_RDONLY)|O_NOFOLLOW|O_CLOEXEC|O_NONBLOCK,0600));
      if(!handle.valid()) {
        if(!create && errno==ENOENT) return {};
        native_failure(path,create?"Cannot create file without overwriting":"Cannot open no-follow pinned file");
      }
      struct stat info{};
      if(::fstat(handle.value,&info)!=0) native_failure(path,"Cannot inspect pinned file");
      if(!S_ISREG(info.st_mode)) fail(path,0,"Import files must be regular files, not directories or links.");
      (void)movable;
      (void)private_create;
#endif
      return std::make_unique<PinnedFile>(parent,name,std::move(handle));
    }
    void write_pinned(PinnedFile &file,std::string_view bytes) {
      if(bytes.size()>file_limit) fail(file.path(),0,"Generated file exceeds the 16 MiB asset limit.");
#if defined(_WIN32)
      DWORD written=0;
      if(!WriteFile(file.handle.value,bytes.data(),DWORD(bytes.size()),&written,nullptr) || written!=bytes.size() || !FlushFileBuffers(file.handle.value))
        native_failure(file.path(),"Cannot write complete pinned file");
#else
      size_t offset=0;
      while(offset<bytes.size()) {
        const auto count=::write(file.handle.value,bytes.data()+offset,bytes.size()-offset);
        if(count<0 && errno==EINTR) continue;
        if(count<=0) native_failure(file.path(),"Cannot write complete pinned file");
        offset+=size_t(count);
      }
      if(::fsync(file.handle.value)!=0) native_failure(file.path(),"Cannot persist pinned file");
#endif
    }
    void move_file(PinnedFile &source,const std::shared_ptr<Directory> &destination,const std::string &name,bool to_backup=false) {
      source.validate(); destination->validate();
      const auto path=destination->path/fs::u8path(name);
#if defined(_WIN32)
      (void)to_backup;
      const auto wide=fs::u8path(name).native();
      const size_t size=offsetof(FILE_RENAME_INFO,FileName)+wide.size()*sizeof(wchar_t);
      std::vector<unsigned char> buffer(size);
      auto *rename=reinterpret_cast<FILE_RENAME_INFO *>(buffer.data());
      rename->ReplaceIfExists=FALSE; rename->RootDirectory=destination->handle.value;
      rename->FileNameLength=DWORD(wide.size()*sizeof(wchar_t));
      std::memcpy(rename->FileName,wide.data(),rename->FileNameLength);
      // Win32 SetFileInformationByHandle rejects a relative RootDirectory.
      // NtSetInformationFile preserves the pinned-directory boundary.
      using SetInformation=NTSTATUS (NTAPI *)(HANDLE,PIO_STATUS_BLOCK,PVOID,ULONG,FILE_INFORMATION_CLASS);
      using StatusError=ULONG (NTAPI *)(NTSTATUS);
      static const auto module=GetModuleHandleW(L"ntdll.dll");
      static const auto set=reinterpret_cast<SetInformation>(module?GetProcAddress(module,"NtSetInformationFile"):nullptr);
      static const auto status_error=reinterpret_cast<StatusError>(module?GetProcAddress(module,"RtlNtStatusToDosError"):nullptr);
      if(!set || !status_error) {SetLastError(ERROR_CALL_NOT_IMPLEMENTED);native_failure(path,"Native handle rename is unavailable");}
      IO_STATUS_BLOCK status{};
      const auto code=set(source.handle.value,&status,rename,ULONG(size),static_cast<FILE_INFORMATION_CLASS>(10));
      if(code<0) {SetLastError(status_error(code));native_failure(path,"Cannot rename pinned file without overwriting");}
#else
      if(to_backup) {
        // Reserve an importer-owned empty backup entry exclusively. renameat
        // then relocates the current source entry atomically into recovery;
        // unlike link+unlink, it cannot discard a substituted project entry.
        const auto reservation=open_file(destination,name,true);
        if(::renameat(source.parent->handle.value,source.name.c_str(),destination->handle.value,name.c_str())!=0)
          native_failure(path,"Cannot rename original into its reserved recovery entry");
      } else {
        // Portable atomic no-replace publication/restore. Only staging/recovery
        // entries are unlinked; no ordinary project originals use this path.
        if(::linkat(source.parent->handle.value,source.name.c_str(),destination->handle.value,name.c_str(),0)!=0)
          native_failure(path,"Cannot link pinned file without overwriting");
      }
      try {
        struct stat pinned{},linked{};
        if(::fstat(source.handle.value,&pinned)!=0 || ::fstatat(destination->handle.value,name.c_str(),&linked,AT_SYMLINK_NOFOLLOW)!=0 ||
           !S_ISREG(linked.st_mode) || pinned.st_dev!=linked.st_dev || pinned.st_ino!=linked.st_ino)
          fail(path,0,"File changed during publication; recovery files must be retained.");
        if(!to_backup) {
          source.validate();
          if(::unlinkat(source.parent->handle.value,source.name.c_str(),0)!=0)
            native_failure(source.path(),"Cannot retire staged/recovery pinned file");
        }
      } catch(const std::exception &error) { throw IncompleteMove(error.what()); }
#endif
      source.parent=destination; source.name=name;
    }
    void remove_file(PinnedFile &file) {
      file.validate();
#if defined(_WIN32)
      FILE_DISPOSITION_INFO disposition{TRUE};
      if(!SetFileInformationByHandle(file.handle.value,FileDispositionInfo,&disposition,sizeof(disposition)))
        native_failure(file.path(),"Cannot remove pinned file");
#else
      if(::unlinkat(file.parent->handle.value,file.name.c_str(),0)!=0) native_failure(file.path(),"Cannot unlink pinned file");
#endif
    }
    void remove_directory(const std::shared_ptr<Directory> &directory) {
      directory->validate();
#if defined(_WIN32)
      FILE_DISPOSITION_INFO disposition{TRUE};
      if(!SetFileInformationByHandle(directory->handle.value,FileDispositionInfo,&disposition,sizeof(disposition)))
        native_failure(directory->path,"Cannot remove pinned staging directory");
#else
      if(::unlinkat(directory->parent->handle.value,directory->name.c_str(),AT_REMOVEDIR)!=0)
        native_failure(directory->path,"Cannot remove pinned staging directory");
#endif
    }
    class SecureTree {
      std::map<std::string,std::shared_ptr<Directory>> directories;
    public:
      std::shared_ptr<Directory> root;
      std::vector<std::string> created_files;
      std::vector<std::shared_ptr<Directory>> created_directories;
      explicit SecureTree(const fs::path &absolute,bool create=false,const std::shared_ptr<Directory> &excluded={}) {
        auto directory=open_directory({},absolute.root_path(),{});
        for(const auto &part : absolute.relative_path()) {
          if(excluded && directory->same(*excluded))
            fail(absolute,0,"Ownership-state directory must be separate from the imported project, including filesystem aliases; do not ship the private key.");
          const auto name=part.u8string();
          bool made=false;
          if(create) made=make_directory(directory,name);
          directory=open_directory(directory,directory->path/part,name);
          if(made) created_directories.push_back(directory);
        }
        if(excluded && directory->same(*excluded))
          fail(absolute,0,"Ownership-state directory must be separate from the imported project; do not ship the private key.");
        root=directory; directories.emplace("",root);
      }
      explicit SecureTree(std::shared_ptr<Directory> directory):root(std::move(directory)) { directories.emplace("",root); }
      std::shared_ptr<Directory> parent(std::string_view relative,bool create=false) {
        const auto path=relative_path(relative).parent_path();
        auto directory=root;
        std::string prefix;
        for(const auto &part : path) {
          if(part==".") continue;
          const auto name=part.u8string();
          if(!prefix.empty()) prefix+='/'; prefix+=name;
          const auto found=directories.find(prefix);
          if(found!=directories.end()) { directory=found->second; directory->validate(); continue; }
          bool made=false;
          if(create) made=make_directory(directory,name);
          directory=open_directory(directory,directory->path/part,name,made);
          if(made) created_directories.push_back(directory);
          directories.emplace(prefix,directory);
        }
        directory->validate(); return directory;
      }
      std::unique_ptr<PinnedFile> file(std::string_view relative,bool create=false,bool movable=true,bool private_create=false) {
        try {
          auto result=open_file(parent(relative,create),fs::u8path(relative).filename().u8string(),create,movable,private_create);
          if(create) created_files.emplace_back(relative);
          return result;
        } catch(const std::system_error &error) {
#if defined(_WIN32)
          const bool missing=error.code().value()==ERROR_FILE_NOT_FOUND || error.code().value()==ERROR_PATH_NOT_FOUND;
#else
          const bool missing=error.code().value()==ENOENT;
#endif
          if(!create && missing) return {};
          throw;
        }
      }
      void write(std::string_view relative,std::string_view bytes) { auto output=file(relative,true); write_pinned(*output,bytes); }
      void validate() const { for(const auto &entry : directories) entry.second->validate(); }
      bool cleanup_directories() noexcept {
        bool complete=true;
        while(!created_directories.empty()) {
          auto directory=created_directories.back(); created_directories.pop_back();
          for(auto i=directories.begin();i!=directories.end();) {
            if(i->second==directory) i=directories.erase(i); else ++i;
          }
          try { remove_directory(directory); } catch(...) { complete=false; }
        }
        directories.clear();
        return complete;
      }
      bool cleanup() noexcept {
        bool complete=true;
        for(auto i=created_files.rbegin();i!=created_files.rend();++i) {
          try { if(auto output=file(*i)) remove_file(*output); } catch(...) { complete=false; }
        }
        return cleanup_directories() && complete;
      }
    };

#if defined(_WIN32)
    struct SecurityApi {
      HMODULE module=LoadLibraryW(L"advapi32.dll");
      ~SecurityApi() { if(module) FreeLibrary(module); }
      template<class T> T get(const char *name) const {
        const auto address=module?GetProcAddress(module,name):nullptr;
        if(!address) fail({},0,"Windows user-private ownership state is unavailable; repair the OS security API.");
        return reinterpret_cast<T>(address);
      }
    };
    void private_windows_handle(HANDLE handle,const fs::path &path,bool initialize) {
      static const SecurityApi api;
      HANDLE token_value=INVALID_HANDLE_VALUE;
      if(!api.get<decltype(&OpenProcessToken)>("OpenProcessToken")(GetCurrentProcess(),TOKEN_QUERY,&token_value))
        native_failure(path,"Cannot identify ownership-state user");
      NativeHandle token(token_value);
      DWORD size=0;
      const auto token_info=api.get<decltype(&GetTokenInformation)>("GetTokenInformation");
      token_info(token.value,TokenUser,nullptr,0,&size);
      std::vector<unsigned char> user(size);
      if(!token_info(token.value,TokenUser,user.data(),size,&size)) native_failure(path,"Cannot read ownership-state user");
      const auto sid=reinterpret_cast<TOKEN_USER *>(user.data())->User.Sid;
      const auto equal_sid=api.get<decltype(&EqualSid)>("EqualSid");
      PSID owner=nullptr; PACL dacl=nullptr; PSECURITY_DESCRIPTOR descriptor=nullptr;
      const auto code=api.get<decltype(&GetSecurityInfo)>("GetSecurityInfo")(handle,SE_FILE_OBJECT,
        OWNER_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION,&owner,nullptr,&dacl,nullptr,&descriptor);
      if(code!=ERROR_SUCCESS) { SetLastError(code); native_failure(path,"Cannot inspect private ownership-state permissions"); }
      struct FreeLocal { HLOCAL value; ~FreeLocal(){if(value) LocalFree(value);} } owner_descriptor{descriptor};
      if(!initialize && (!owner || !equal_sid(owner,sid)))
        fail(path,0,"Ownership-state directory/key must be owned by the current user; choose a private external state directory.");
      if(initialize) {
        LPWSTR sid_text=nullptr;
        if(!api.get<decltype(&ConvertSidToStringSidW)>("ConvertSidToStringSidW")(sid,&sid_text)) native_failure(path,"Cannot encode current user SID");
        FreeLocal sid_storage{sid_text};
        const std::wstring text=L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;"+std::wstring(sid_text)+L")";
        PSECURITY_DESCRIPTOR secure=nullptr;
        if(!api.get<decltype(&ConvertStringSecurityDescriptorToSecurityDescriptorW)>("ConvertStringSecurityDescriptorToSecurityDescriptorW")(
          text.c_str(),SDDL_REVISION_1,&secure,nullptr)) native_failure(path,"Cannot build private ownership-state ACL");
        FreeLocal secure_storage{secure};
        BOOL present=FALSE,defaulted=FALSE; PACL secure_dacl=nullptr;
        if(!api.get<decltype(&GetSecurityDescriptorDacl)>("GetSecurityDescriptorDacl")(secure,&present,&secure_dacl,&defaulted) || !present)
          native_failure(path,"Cannot read private ownership-state ACL");
        const auto result=api.get<decltype(&SetSecurityInfo)>("SetSecurityInfo")(handle,SE_FILE_OBJECT,
          OWNER_SECURITY_INFORMATION|DACL_SECURITY_INFORMATION|PROTECTED_DACL_SECURITY_INFORMATION,sid,nullptr,secure_dacl,nullptr);
        if(result!=ERROR_SUCCESS) { SetLastError(result); native_failure(path,"Cannot restrict ownership-state ACL"); }
        return;
      }
      if(!dacl) fail(path,0,"Ownership-state key/directory is not user-private; choose a new private external state directory.");
      std::array<DWORD,SECURITY_MAX_SID_SIZE/sizeof(DWORD)> system_sid{}; DWORD system_size=DWORD(sizeof(system_sid));
      if(!api.get<decltype(&CreateWellKnownSid)>("CreateWellKnownSid")(WinLocalSystemSid,nullptr,system_sid.data(),&system_size))
        native_failure(path,"Cannot inspect ownership-state ACL");
      const auto get_ace=api.get<decltype(&GetAce)>("GetAce");
      for(DWORD i=0;i<dacl->AceCount;++i) {
        void *raw=nullptr;
        if(!get_ace(dacl,i,&raw)) native_failure(path,"Cannot inspect ownership-state ACL entry");
        const auto header=static_cast<ACE_HEADER *>(raw);
        if(header->AceType==ACCESS_DENIED_ACE_TYPE) continue;
        if(header->AceType!=ACCESS_ALLOWED_ACE_TYPE) fail(path,0,"Unsupported ownership-state ACL; choose a new private external state directory.");
        const auto ace=static_cast<ACCESS_ALLOWED_ACE *>(raw);
        if(ace->Mask && !equal_sid(&ace->SidStart,sid) && !equal_sid(&ace->SidStart,system_sid.data()))
          fail(path,0,"Ownership-state key/directory grants another user access; choose a new private external state directory.");
      }
    }
#endif
    fs::path default_state_directory() {
#if defined(_WIN32)
      const DWORD size=GetEnvironmentVariableW(L"LOCALAPPDATA",nullptr,0);
      if(!size) fail({},0,"LOCALAPPDATA is unavailable; supply a private ownership-state directory outside the project.");
      std::wstring path(size,L'\0');
      const auto length=GetEnvironmentVariableW(L"LOCALAPPDATA",path.data(),size);
      if(!length || length>=size) fail({},0,"Cannot resolve the user ownership-state directory.");
      path.resize(length);
      return fs::path(path)/"32blit-sdk"/"obj-import";
#else
      if(const auto state=std::getenv("XDG_STATE_HOME")) if(*state) return fs::u8path(state)/"32blit-sdk"/"obj-import";
      const auto home=std::getenv("HOME");
      if(!home || !*home) fail({},0,"HOME is unavailable; supply a private ownership-state directory outside the project.");
      return fs::u8path(home)/".local"/"state"/"32blit-sdk"/"obj-import";
#endif
    }
    std::string random_key() {
      std::string key(32,'\0');
#if defined(_WIN32)
      const auto library=LoadLibraryW(L"bcrypt.dll");
      if(!library) native_failure({},"Cannot load OS cryptographic random source");
      struct Unload { HMODULE value; ~Unload(){FreeLibrary(value);} } unload{library};
      using Generate=LONG (WINAPI *)(void *,unsigned char *,ULONG,ULONG);
      const auto generate=reinterpret_cast<Generate>(GetProcAddress(library,"BCryptGenRandom"));
      if(!generate || generate(nullptr,reinterpret_cast<unsigned char *>(key.data()),ULONG(key.size()),2)<0)
        fail({},0,"Cannot obtain cryptographic randomness for the private importer ownership key.");
#else
      NativeHandle random(::open("/dev/urandom",O_RDONLY|O_NOFOLLOW|O_CLOEXEC));
      if(!random.valid()) native_failure({},"Cannot open OS cryptographic random source");
      size_t offset=0;
      while(offset<key.size()) {
        const auto count=::read(random.value,key.data()+offset,key.size()-offset);
        if(count<0 && errno==EINTR) continue;
        if(count<=0) native_failure({},"Cannot read OS cryptographic random source");
        offset+=size_t(count);
      }
#endif
      return key;
    }
    std::string ownership_key(SecureTree &project,const ModelImportOptions &options,bool allow_create) {
      auto path=options.trusted_state_directory.empty()?default_state_directory():options.trusted_state_directory;
      if(!path.is_absolute()) fail(path,0,"Ownership-state directory must be absolute and outside the imported project.");
      path=path.lexically_normal();
      const auto resolved=fs::weakly_canonical(path);
      const auto &project_path=project.root->path;
      if(resolved==project_path || path_inside(project_path,resolved) || path_inside(resolved,project_path))
        fail(path,0,"Ownership-state directory must be separate from, not inside/above, the imported project; do not ship the private key.");
      if(!allow_create && !fs::exists(path))
        fail(path,0,"No trusted ownership key exists for this user/workstation. Import the model to a new output path; foreign/unsigned ownership is never accepted.");
      SecureTree state(path,allow_create,project.root);
      for(auto ancestor=project.root;ancestor;ancestor=ancestor->parent) {
        if(state.root->same(*ancestor))
          fail(path,0,"Ownership-state directory must be separate from, not above, the imported project; do not ship the private key.");
      }
#if defined(_WIN32)
      const bool created=std::find(state.created_directories.begin(),state.created_directories.end(),state.root)!=state.created_directories.end();
      if(created) {
        NativeHandle permissions(open_relative(state.root->parent->handle.value,state.root->name,WRITE_DAC|WRITE_OWNER|READ_CONTROL,true));
        if(!permissions.valid()) native_failure(path,"Cannot secure ownership-state directory");
        private_windows_handle(permissions.value,path,true);
      }
      private_windows_handle(state.root->handle.value,path,false);
#else
      struct stat directory_info{};
      if(::fstat(state.root->handle.value,&directory_info)!=0) native_failure(path,"Cannot inspect ownership-state permissions");
      if(directory_info.st_uid!=::geteuid() || (directory_info.st_mode&0077))
        fail(path,0,"Ownership-state directory must be owned by this user with mode 0700; choose a private external state directory.");
#endif
      auto key=state.file("ownership.key",false,false);
      if(!key) {
        if(!allow_create) fail(path,0,"Trusted ownership key is missing. Import to a new output path; do not adopt foreign or unsigned sidecars.");
        const auto bytes=random_key();
        // Exclusive create: another importer may have initialized the same key.
        bool created_key=false;
        try { key=state.file("ownership.key",true,false,true); created_key=true; }
        catch(const std::system_error &error) {
#if defined(_WIN32)
          if(error.code().value()!=ERROR_FILE_EXISTS && error.code().value()!=ERROR_ALREADY_EXISTS) throw;
#else
          if(error.code().value()!=EEXIST) throw;
#endif
          key=state.file("ownership.key",false,false); if(!key) throw;
        }
        if(created_key) {
#if defined(_WIN32)
          private_windows_handle(key->handle.value,key->path(),true);
#endif
          write_pinned(*key,bytes);
        }
      }
#if defined(_WIN32)
      private_windows_handle(key->handle.value,key->path(),false);
      BY_HANDLE_FILE_INFORMATION key_info{};
      if(!GetFileInformationByHandle(key->handle.value,&key_info) || key_info.nNumberOfLinks!=1)
        fail(key->path(),0,"Private ownership key must not have hard-link aliases.");
#else
      struct stat key_info{};
      if(::fstat(key->handle.value,&key_info)!=0) native_failure(key->path(),"Cannot inspect private ownership key");
      if(key_info.st_uid!=::geteuid() || (key_info.st_mode&0077) || key_info.st_nlink!=1)
        fail(key->path(),0,"Ownership key must be user-owned, mode 0600, with no hard-link aliases; choose a new private external state directory.");
#endif
      const auto bytes=key->read();
      if(bytes.size()!=32) fail(key->path(),0,"Private ownership key is incomplete/corrupt. Retry after concurrent imports finish, or use new private state and import to a new output.");
      return bytes;
    }

    ModelImportAxis axis_named(const Json &value,const fs::path &file) {
      for(size_t index=0;index<axis_names.size();++index)
        if(value.is_string() && value.get_ref<const std::string &>()==axis_names[index]) return ModelImportAxis(index);
      fail(file,0,"Import transform axes must be one of +x, -x, +y, -y, +z or -z.");
      return ModelImportAxis::PositiveY;
    }
    // The sidecar records only a transform that differs from the default, so older records read as the default.
    ModelImportTransform recorded_transform(const Json &record,const fs::path &file) {
      ModelImportTransform result;
      const auto found=record.find("transform");
      if(found==record.end()) return result;
      const auto scale=found->is_object()?found->find("scale"):found->end();
      if(!found->is_object() || scale==found->end() || !scale->is_number() || !found->contains("up") || !found->contains("forward"))
        fail(file,0,"Import transform must record scale, up and forward.");
      result.scale=scale->get<double>();
      result.up=axis_named(found->at("up"),file);
      result.forward=axis_named(found->at("forward"),file);
      return result;
    }

    struct Built {
      std::map<std::string,std::shared_ptr<const std::string>> generated;
      std::map<std::string,std::shared_ptr<const std::string>> snapshots;
      Json sources=Json::array();
      std::string snapshot_model;
      std::vector<ModelImportDiagnostic> diagnostics;
      std::map<std::string,ModelImportDiagnostic> origins;
      size_t material_count=0;
    };

    // Flat per-face colours become one submesh per colour, which costs nothing
    // at runtime; only gradients need the optional per-vertex "colors" stream.
    enum class ColorMode { None, PerFace, PerVertex };
    ColorMode color_mode(const SourceMesh &mesh) {
      if(mesh.colors.empty()) return ColorMode::None;
      constexpr Rgb white{{255,255,255}};
      bool all_white=true,per_face=true;
      for(const auto &triangle : mesh.triangles) {
        const auto &a=mesh.colors[triangle.corners[0]],&b=mesh.colors[triangle.corners[1]],&c=mesh.colors[triangle.corners[2]];
        all_white=all_white && a==white && b==white && c==white;
        per_face=per_face && a==b && a==c;
      }
      return all_white?ColorMode::None:per_face?ColorMode::PerFace:ColorMode::PerVertex;
    }
    // Mirrors the ProjectAssets loader, which rejects exactly-zero float cross products.
    bool degenerate(const std::array<Vec,3> &p) {
      const Vec normal=cross(p[1]-p[0],p[2]-p[0]);
      return normal.x==0 && normal.y==0 && normal.z==0;
    }
    SourceMesh read_source(SourceFiles &files,const ModelImportTransform &transform) {
      const auto extension=lower_extension(files.model());
      if(extension==".obj") return read_obj(files);
      if(extension==".fbx") return read_fbx(files);
      return read_gltf(files,transform);
    }

    // The one native writer: every reader's SourceMesh becomes the mesh, its
    // materials, copied textures and any skeleton/animation sidecars here.
    Built build(const fs::path &input,const fs::path &root,const std::string &mesh,const std::string &asset_dir,const std::string &source_dir,
                const ModelImportTransform &transform) {
      const auto placed=placement(transform,input);
      SourceFiles files(input);
      auto source=read_source(files,transform);
      const auto &model=files.model();
      Built result;
      result.origins.emplace(mesh,ModelImportDiagnostic{model,0,{}});
      result.diagnostics=std::move(source.diagnostics);
      std::vector<std::string> textures;
      for(const auto &texture : source.textures) {
        textures.push_back(asset_dir+"/t"+std::to_string(textures.size())+texture.extension);
        result.generated.emplace(textures.back(),texture.bytes);
      }
      const auto write_material=[&](const SourceMaterial &material,const std::array<int,3> &color) {
        const std::string path=asset_dir+"/m"+std::to_string(result.material_count++)+".material.json";
        Json descriptor={{"version",1},{"color",color}};
        result.origins.emplace(path,ModelImportDiagnostic{material.file,material.line,{}});
        if(material.texture>=0) {
          const auto &texture=textures[size_t(material.texture)];
          descriptor["texture"]=texture;
          result.origins.emplace(texture,ModelImportDiagnostic{material.file,material.line,source.textures[size_t(material.texture)].origin});
        }
        result.generated.emplace(path,std::make_shared<const std::string>(descriptor.dump()+"\n"));
        return path;
      };
      std::vector<std::string> materials;
      for(const auto &material : source.materials) materials.push_back(write_material(material,material.color));

      auto mode=color_mode(source);
      constexpr Rgb white{{255,255,255}};
      const auto face_color=[&](const SourceTriangle &triangle) { return mode==ColorMode::PerFace?source.colors[triangle.corners[0]]:white; };
      if(mode==ColorMode::PerFace) {
        std::set<std::pair<uint32_t,Rgb>> runs;
        for(const auto &triangle : source.triangles) runs.emplace(triangle.slot,face_color(triangle));
        if(runs.size()>64) {
          mode=ColorMode::PerVertex;
          result.diagnostics.push_back({model,0,"More than 64 material/colour combinations; vertex colours are stored per vertex instead of as flat-colour submeshes."});
        }
      }
      struct Output { std::string name,material; std::vector<uint32_t> indices; };
      std::vector<Output> outputs;
      std::map<std::pair<uint32_t,Rgb>,size_t> output_index;
      std::map<std::pair<int,Rgb>,std::string> tinted;
      const SourceMaterial untextured_white{{{255,255,255}},-1,model,0};
      const auto output_for=[&](const SourceTriangle &triangle) -> Output & {
        const auto color=face_color(triangle);
        const auto key=std::make_pair(triangle.slot,color);
        if(const auto found=output_index.find(key);found!=output_index.end()) return outputs[found->second];
        if(outputs.size()==64) fail(model,triangle.line,"Mesh exceeds 64 material submeshes; merge materials in the source model.");
        const auto &slot=source.slots[triangle.slot];
        Output output{slot.name,slot.material>=0?materials[size_t(slot.material)]:std::string{},{}};
        if(color!=white) {
          // A flat face colour multiplies the base colour, exactly as a vertex colour would.
          auto &path=tinted[{slot.material,color}];
          if(path.empty()) {
            const auto &base=slot.material>=0?source.materials[size_t(slot.material)]:untextured_white;
            std::array<int,3> product{};
            for(size_t i=0;i<3;++i) product[i]=(base.color[i]*color[i]+127)/255;
            path=write_material(base,product);
          }
          output.material=path;
          char hex[8];
          std::snprintf(hex,sizeof(hex),"#%02x%02x%02x",color[0],color[1],color[2]);
          output.name+=std::string(" | color:")+hex;
        }
        output_index.emplace(key,outputs.size());
        outputs.push_back(std::move(output));
        return outputs.back();
      };

      const bool has_skin=!source.skin.empty();
      Json vertices=Json::array(),colors=Json::array(),skin=Json::array();
      using VertexKey=std::tuple<std::array<float,8>,Rgb,std::array<uint8_t,4>>;
      std::map<VertexKey,uint32_t> unique;
      size_t skipped=0,total_indices=0;
      for(const auto &triangle : source.triangles) {
        std::array<Vec,3> positions;
        for(size_t corner=0;corner<3;++corner) {
          const auto p=place(source.positions[triangle.corners[corner]],placed,placed.scale);
          if(!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) ||
             std::abs(p.x)>1e6 || std::abs(p.y)>1e6 || std::abs(p.z)>1e6)
            fail(model,triangle.line,"Position magnitude exceeds the supported 1e6 bound; lower the import scale or scale the source model down.");
          positions[corner]={double(float(p.x)),double(float(p.y)),double(float(p.z))};
        }
        if(degenerate(positions)) { ++skipped; continue; }
        if(total_indices+3>196605) fail(model,triangle.line,"Mesh exceeds 196605 triangle indices; simplify the source mesh.");
        total_indices+=3;
        const Vec face_normal=unit(cross(positions[1]-positions[0],positions[2]-positions[0]),model,triangle.line);
        auto &output=output_for(triangle);
        for(size_t corner=0;corner<3;++corner) {
          const auto index=triangle.corners[corner];
          const auto n=place(source.normals[index],placed,1);
          const double scale=std::max({std::abs(n.x),std::abs(n.y),std::abs(n.z)});
          // Missing or unusable normals fall back to the flat face normal.
          const Vec normal=std::isfinite(scale) && scale>0?unit(n,model,triangle.line):face_normal;
          const auto &uv=source.uvs[index];
          if(!std::isfinite(float(uv.x)) || !std::isfinite(float(uv.y))) fail(model,triangle.line,"Texture coordinates must be finite.");
          const std::array<float,8> row{{float(positions[corner].x),float(positions[corner].y),float(positions[corner].z),
                                         float(normal.x),float(normal.y),float(normal.z),float(uv.x),float(uv.y)}};
          const Rgb color=mode==ColorMode::PerVertex?source.colors[index]:white;
          const std::array<uint8_t,4> weights=has_skin?source.skin[index]:std::array<uint8_t,4>{};
          const VertexKey key{row,color,weights};
          auto found=unique.find(key);
          if(found==unique.end()) {
            if(vertices.size()==65535) fail(model,triangle.line,"Mesh exceeds 65535 vertices after UV/normal/colour seams; split the source mesh.");
            found=unique.emplace(key,uint32_t(vertices.size())).first;
            vertices.push_back(row);
            if(mode==ColorMode::PerVertex) colors.push_back(color);
            if(has_skin) skin.push_back(weights);
          }
          output.indices.push_back(found->second);
        }
      }
      if(skipped) result.diagnostics.push_back({model,0,"Skipped "+std::to_string(skipped)+" zero-area triangle(s)."});
      if(outputs.empty()) fail(model,0,"Model contains no triangle geometry.");
      Json primitives=Json::array();
      for(auto &output : outputs) {
        Json descriptor={{"name",std::move(output.name)},{"indices",std::move(output.indices)}};
        if(!output.material.empty()) descriptor["material"]=std::move(output.material);
        primitives.push_back(std::move(descriptor));
      }
      Json descriptor={{"version",1},{"vertices",std::move(vertices)},{"primitives",std::move(primitives)}};
      if(mode==ColorMode::PerVertex) descriptor["colors"]=std::move(colors);
      if(has_skin) descriptor["skin"]=std::move(skin);
      result.generated.emplace(mesh,std::make_shared<const std::string>(descriptor.dump()+"\n"));
      if(!source.bones.empty()) {
        Json bones=Json::array();
        for(const auto &bone : source.bones) {
          std::array<float,10> rest{};
          for(size_t i=0;i<10;++i) rest[i]=float(bone.rest[i]);
          std::array<float,12> bind{};
          for(size_t i=0;i<12;++i) bind[i]=float(bone.bind[i]);
          Json row={{"name",bone.name},{"rest",rest},{"inverse_bind",bind}};
          if(bone.parent>=0) row["parent"]=bone.parent;
          bones.push_back(std::move(row));
        }
        const std::string path=asset_dir+"/s0.skel.json";
        Json skel={{"version",1},{"bones",std::move(bones)}};
        result.origins.emplace(path,ModelImportDiagnostic{model,0,{}});
        result.generated.emplace(path,std::make_shared<const std::string>(skel.dump()+"\n"));
      }
      if(!source.clips.empty()) {
        Json clips=Json::array();
        for(const auto &clip : source.clips) {
          Json tracks=Json::array();
          for(const auto &track : clip.tracks) {
            Json keys=Json::array();
            for(const auto &key : track.keys) {
              std::array<float,11> row{};
              row[0]=float(key.time);
              for(size_t i=0;i<10;++i) row[i+1]=float(key.pose[i]);
              keys.push_back(row);
            }
            tracks.push_back({{"bone",track.bone},{"keys",std::move(keys)}});
          }
          clips.push_back({{"name",clip.name},{"tracks",std::move(tracks)}});
        }
        const std::string path=asset_dir+"/a0.anim3d.json";
        Json anim={{"version",1},{"clips",std::move(clips)}};
        result.origins.emplace(path,ModelImportDiagnostic{model,0,{}});
        result.generated.emplace(path,std::make_shared<const std::string>(anim.dump()+"\n"));
      }
      for(const auto &[file,bytes] : files.files()) {
        const auto relative=file.lexically_relative(files.root()).generic_u8string();
        const auto snapshot=source_dir+"/"+relative;
        result.snapshots.emplace(snapshot,bytes);
        result.sources.push_back({{"original",portable_source(root,files.root(),file)},{"external",!path_inside(root,file)},
                                  {"snapshot",snapshot},{"sha256",hash_bytes(*bytes)}});
        if(file==model) result.snapshot_model=snapshot;
      }
      return result;
    }

    struct Staging {
      fs::path directory;
      std::unique_ptr<SecureTree> tree;
      bool retained=false;
      explicit Staging(SecureTree &project) {
        static std::atomic<uint64_t> sequence{0};
        for(size_t attempt=0;attempt<1000;++attempt) {
          const auto name=".obj-import-"+std::to_string(sequence.fetch_add(1));
          if(!make_directory(project.root,name)) continue;
          directory=project.root->path/name;
          tree=std::make_unique<SecureTree>(open_directory(project.root,directory,name,true));
          return;
        }
        fail(project.root->path,0,"Cannot reserve import staging; inspect backups before removing abandoned .obj-import-* directories.");
      }
      ~Staging() {
        if(!retained && tree && tree->cleanup()) {
          // Unknown/concurrent files are left intact.
          try { remove_directory(tree->root); } catch(...) {}
        }
      }
    };
    struct Publication {
      std::string path;
      const std::string *bytes=nullptr;
      std::string expected;
      bool has_original=false;
    };
    void publish(SecureTree &project,Staging &staging,const std::vector<Publication> &files,const ModelImportOptions &options) {
      struct Operation {
        const Publication *publication;
        std::shared_ptr<Directory> destination,backup;
        std::unique_ptr<PinnedFile> original,output;
        bool backed_up=false,published=false;
      };
      std::vector<Operation> operations;
      operations.reserve(files.size());
      try {
        // Pin every parent and file before any destructive operation. Retain
        // these handles for backup, publication and rollback, not just checks.
        for(const auto &file : files) {
          const auto destination=project.parent(file.path,true);
          const auto name=fs::u8path(file.path).filename().u8string();
          auto original=open_file(destination,name,false,false);
          if(file.has_original) {
            if(!original || hash_bytes(original->read())!=file.expected)
              fail(destination->path/fs::u8path(name),0,"Owned file changed on disk; restore it or import to a new output path.");
          } else if(original) fail(original->path(),0,"Import would overwrite an unrelated/colliding file; choose a different mesh path.");
          auto backup=file.has_original?staging.tree->parent("backup/"+file.path,true):std::shared_ptr<Directory>{};
          auto output=file.bytes?staging.tree->file("new/"+file.path):std::unique_ptr<PinnedFile>{};
          if(file.bytes && (!output || hash_bytes(output->read())!=hash_bytes(*file.bytes)))
            fail(staging.directory,0,"Staged bytes changed before publication; import aborted.");
          operations.push_back({&file,destination,backup,std::move(original),std::move(output),false,false});
        }
        if(options.checkpoint) options.checkpoint(ModelImportCheckpoint::ParentsPinned,{});
        project.validate(); staging.tree->validate();
        for(auto &operation : operations) {
          const auto &file=*operation.publication;
          const auto name=fs::u8path(file.path).filename().u8string();
          if(file.has_original) {
#if defined(_WIN32)
            // Acquire DELETE only at mutation time. The read handle remains
            // pinned until this replacement handle has been opened and checked.
            auto writable=open_file(operation.destination,name);
            if(!writable || hash_bytes(writable->read())!=file.expected)
              fail(operation.destination->path/fs::u8path(name),0,"Owned file changed during publication; resolve concurrent edits.");
            operation.original=std::move(writable);
#endif
            operation.original->validate();
            if(!operation.original || hash_bytes(operation.original->read())!=file.expected)
              fail(operation.destination->path/fs::u8path(name),0,"Owned file changed during publication; resolve concurrent edits.");
            // Record the recovery name before any multi-syscall POSIX move.
            staging.tree->created_files.push_back("backup/"+file.path);
            try { move_file(*operation.original,operation.backup,name,true); }
            catch(const IncompleteMove &) { staging.retained=true; throw; }
            operation.backed_up=true;
            if(hash_bytes(operation.original->read())!=file.expected)
              fail(operation.original->path(),0,"Backed-up original changed during publication; recovery is required.");
          }
          if(file.bytes) {
            try { move_file(*operation.output,operation.destination,name); }
            catch(const IncompleteMove &) { staging.retained=true; throw; }
            operation.published=true;
            if(options.checkpoint) options.checkpoint(ModelImportCheckpoint::FilePublished,file.path);
          }
          project.validate();
        }
      } catch(const std::exception &original) {
        std::string rollback_error;
        for(auto i=operations.rbegin();i!=operations.rend();++i) {
          if(i->published) {
            try {
              if(hash_bytes(i->output->read())!=hash_bytes(*i->publication->bytes))
                fail(i->output->path(),0,"Published output was edited concurrently; it will not be deleted.");
              remove_file(*i->output); i->output.reset();
            } catch(const std::exception &error) { rollback_error+=std::string(error.what())+"; "; }
          }
          if(i->backed_up) {
            try { move_file(*i->original,i->destination,fs::u8path(i->publication->path).filename().u8string()); }
            catch(const std::exception &error) { rollback_error+=std::string(error.what())+"; "; }
          }
        }
        if(staging.retained || !rollback_error.empty()) {
          staging.retained=true;
          fail(project.root->path,0,std::string(original.what())+" Rollback/recovery could not safely discard all staged data: "+rollback_error+
            " Original backups retained at "+staging.directory.u8string()+". Resolve concurrent changes and restore backups before retrying.");
        }
        // Created destination directories are removed only through their pinned
        // handles; pre-existing and externally populated directories are kept.
        operations.clear();
        project.cleanup_directories();
        throw;
      }
    }
    void output_namespace(std::string_view text,const fs::path &root) {
      for(const auto &part : relative_path(text)) {
        auto name=part.u8string();
        std::transform(name.begin(),name.end(),name.begin(),[](unsigned char c){return char(std::tolower(c));});
        if(name.compare(0,12,".obj-import-")==0)
          fail(root/fs::u8path(text),0,"The .obj-import-* output namespace is reserved for transaction staging; choose a different output path.");
      }
    }
    std::map<std::string,std::string> owned_hashes(const Json &provenance,const std::string &mesh,const std::string &asset_dir,const fs::path &file) {
      std::map<std::string,std::string> result;
      if(!provenance.contains("owned") || !provenance["owned"].is_array()) fail(file,0,"Invalid importer ownership list.");
      for(const auto &entry : provenance["owned"]) {
        const auto path=entry.at("path").get<std::string>(),hash=entry.at("sha256").get<std::string>();
        relative_path(path,file);
        if(path!=mesh) {
          if(path.compare(0,asset_dir.size()+1,asset_dir+"/")!=0)
            fail(file,0,"Provenance claims a file outside this import's generated directory.");
          const auto name=path.substr(asset_dir.size()+1);
          const auto suffix=name.find('.');
          const auto digits=suffix==name.npos?std::string{}:name.substr(1,suffix-1);
          if(name.size()<3 || digits.empty() || digits.find_first_not_of("0123456789")!=digits.npos ||
             (digits.size()>1 && digits.front()=='0') ||
             !((name.front()=='m' && name.substr(suffix)==".material.json") ||
               (name.front()=='s' && name.substr(suffix)==".skel.json") ||
               (name.front()=='a' && name.substr(suffix)==".anim3d.json") ||
               (name.front()=='t' && (name.substr(suffix)==".png" || name.substr(suffix)==".jpg" || name.substr(suffix)==".jpeg"))))
            fail(file,0,"Provenance claims a non-canonical importer-generated filename; import to a new output path.");
        }
        if(hash.size()!=64 || hash.find_first_not_of("0123456789abcdef")!=hash.npos || !result.emplace(path,hash).second)
          fail(file,0,"Invalid or duplicate owned-file hash.");
      }
      if(!result.count(mesh)) fail(file,0,"Provenance does not own its mesh descriptor.");
      return result;
    }
    ModelImportResult execute(const fs::path &requested_source,const fs::path &requested_root,std::string_view requested_mesh,bool reimport,const ModelImportOptions &options) {
      ModelImportResult result;
      fs::path diagnostic_file=requested_source;
      try {
        const auto root=fs::canonical(requested_root);
        if(!fs::is_directory(root)) fail(root,0,"Expected an existing project root directory.");
        const auto mesh=relative_path(requested_mesh).generic_u8string();
        if(mesh.size()>63 || !ends_with(mesh,mesh_suffix) || fs::u8path(mesh).filename().u8string().size()<=mesh_suffix.size())
          fail(root/fs::u8path(mesh),0,"Output must be a named .mesh.json path of at most 63 UTF-8 bytes.");
        // Before key creation, staging or any output write.
        output_namespace(mesh,root);
        SecureTree project(root);
        const auto provenance_path=mesh+".import.json";
        const auto provenance_file=root/fs::u8path(provenance_path);
        diagnostic_file=provenance_file;
        const auto identifier=hash_bytes(mesh).substr(0,16);
        // The "obj" directory, staging, state-key and "sdk-static-obj" importer names predate
        // glTF/FBX support; they stay so existing imports keep their ownership and reimport.
        const auto asset_dir="assets/obj/i"+identifier,source_dir="sources/obj/i"+identifier;
        std::map<std::string,std::string> originals,snapshot_originals;
        std::string provenance_original;
        Json previous;
        std::string key,external_note;
        fs::path input=requested_source;
        if(reimport) {
          const auto sidecar=project.file(provenance_path,false,false);
          if(!sidecar) fail(provenance_file,0,"Import provenance is missing; import to a new output path.");
          provenance_original=sidecar->read();
          try { previous=Json::parse(provenance_original); }
          catch(const Json::exception &) {
            fail(provenance_file,0,"Invalid/unauthenticated import provenance; import the model to a new output path. No files were changed.");
          }
          if(!previous.is_object() || previous.value("version",Json{})!=2 || previous.value("importer",Json{})!="sdk-static-obj" || previous.value("mesh",Json{})!=mesh)
            fail(provenance_file,0,"Unsupported/unsigned import provenance; import to a new output path. Ownership cannot be adopted from a project.");
          key=ownership_key(project,options,false);
          const auto authentication=previous.find("authentication");
          if(authentication==previous.end() || !authentication->is_string())
            fail(provenance_file,0,"Unsigned/forged import provenance; import to a new output path. No ownership claims were accepted.");
          const auto signature=authentication->get<std::string>();
          previous.erase("authentication");
          if(!same_authentication(authenticate(key,previous),signature))
            fail(provenance_file,0,"Import provenance was edited or belongs to another user/workstation; import to a new output path. No ownership claims were accepted.");
          originals=owned_hashes(previous,mesh,asset_dir,provenance_file);
          for(const auto &[path,hash] : originals) {
            const auto file=project.file(path,false,false);
            if(!file || hash_bytes(file->read())!=hash)
              fail(root/fs::u8path(path),0,"Generated output was edited externally. Restore it or import to a new mesh path; no files were changed.");
          }
          bool edited_snapshot=false;
          if(!previous.at("sources").is_array()) fail(provenance_file,0,"Invalid source provenance.");
          for(const auto &entry : previous.at("sources")) {
            const auto snapshot=entry.at("snapshot").get<std::string>();
            if(snapshot.compare(0,source_dir.size()+1,source_dir+"/")!=0) fail(provenance_file,0,"Source snapshot escapes this import's source directory.");
            const auto file=project.file(snapshot,false,false);
            if(file) {
              const auto actual=hash_bytes(file->read());
              snapshot_originals.emplace(snapshot,actual);
              edited_snapshot=edited_snapshot || actual!=entry.at("sha256").get<std::string>();
            } else edited_snapshot=true;
          }
          const auto snapshot=previous.at("source_snapshot").get<std::string>();
          if(snapshot.compare(0,source_dir.size()+1,source_dir+"/")!=0) fail(provenance_file,0,"Invalid model source snapshot path.");
          const auto local=project_file(root,snapshot);
          // Only a project-relative source can be found again. An external source is
          // recorded by file name alone, so it is rebuilt from its project snapshot;
          // records written before that still hold an absolute path and keep using it.
          const auto original_project=previous.value("original_source_project",std::string{});
          const auto recorded=fs::u8path(previous.value("original_source",std::string{}));
          fs::path original;
          if(!original_project.empty()) original=project_file(root,original_project);
          else if(recorded.is_absolute()) original=recorded;
          if(input.empty()) {
            if(edited_snapshot || previous.value("source_mode",std::string{})=="snapshot" || original.empty() || !fs::is_regular_file(original)) input=local;
            else input=original;
            if(original.empty())
              external_note="The original model is outside the project, so only its name ("+recorded.filename().u8string()+
                ") is recorded; it was rebuilt from the project copy "+snapshot+". Replace that copy, or reimport with the changed source, to pick up outside edits.";
          }
          else if(edited_snapshot && fs::weakly_canonical(input)!=fs::weakly_canonical(local))
            fail(local,0,"Local source snapshots were edited. Reimport them without an override, or preserve/revert those edits before replacing the source.");
        } else if(project.file(provenance_path,false,false)) fail(provenance_file,0,"Import provenance already exists; reimport or choose a different output path.");
        diagnostic_file=input;
        if(input.empty()) fail(input,0,"Choose a model source file.");
        if(!is_model_import_source(input)) fail(input,0,"Source must be a static .obj, .gltf, .glb or .fbx model.");
        // A reimport repeats the recorded scale and axes unless the caller passes new ones.
        const auto transform=options.transform?*options.transform:reimport?recorded_transform(previous,provenance_file):ModelImportTransform{};
        auto built=build(input,root,mesh,asset_dir,source_dir,transform);
        result.diagnostics=std::move(built.diagnostics);
        if(!external_note.empty()) result.diagnostics.push_back({provenance_file,0,external_note});
        for(const auto &entry : built.generated) output_namespace(entry.first,root);
        for(const auto &entry : built.snapshots) output_namespace(entry.first,root);
        if(key.empty()) key=ownership_key(project,options,true);
        Staging staging(project);
        const auto staged_root=staging.directory/"new";
        for(const auto &[path,bytes] : built.generated) staging.tree->write("new/"+path,*bytes);
        const auto canonical_source=fs::canonical(input);
        const bool external=!path_inside(root,canonical_source);
        Json provenance={{"version",2},{"importer","sdk-static-obj"},{"mesh",mesh},
                         {"original_source",portable_source(root,canonical_source.parent_path(),canonical_source)},
                         {"original_source_external",external},{"source_snapshot",built.snapshot_model},
                         {"sources",built.sources},{"owned",Json::array()}};
        provenance["original_source_project"]=external?std::string{}:canonical_source.lexically_relative(root).generic_u8string();
        provenance["source_mode"]=path_inside(root/fs::u8path(source_dir),canonical_source)?"snapshot":"original";
        if(!(transform==ModelImportTransform{}))
          provenance["transform"]={{"scale",transform.scale},{"up",axis_names[size_t(transform.up)]},{"forward",axis_names[size_t(transform.forward)]}};
        // Keep the external origin when intentionally rebuilding editable local
        // snapshots, so an unchanged snapshot still has its original provenance.
        // An older record's absolute origin is reduced to its file name.
        if(reimport && path_inside(root/fs::u8path(source_dir),canonical_source)) {
          const auto project_origin=previous.value("original_source_project",std::string{});
          provenance["original_source"]=project_origin.empty()?fs::u8path(previous.value("original_source",std::string{})).filename().u8string():project_origin;
          provenance["original_source_project"]=project_origin;
          provenance["original_source_external"]=project_origin.empty();
        }
        std::vector<Publication> operations;
        for(const auto &[path,bytes] : built.generated) {
          provenance["owned"].push_back({{"path",path},{"sha256",hash_bytes(*bytes)}});
          const auto old=originals.find(path);
          operations.push_back({path,bytes.get(),old==originals.end()?std::string{}:old->second,old!=originals.end()});
          if(path!=mesh) result.related_files.push_back(path);
        }
        for(const auto &[path,hash] : originals)
          if(!built.generated.count(path)) operations.push_back({path,nullptr,hash,true});
        for(const auto &[path,bytes] : built.snapshots) {
          result.related_files.push_back(path);
          const auto destination=root/fs::u8path(path);
          const auto existing=project.file(path,false,false);
          if(reimport && existing) {
            const auto authored=std::find_if(built.sources.begin(),built.sources.end(),[&](const Json &entry) {
              return entry.at("snapshot")==path && !entry.at("external").get<bool>() && entry.at("original")==path;
            });
            if(authored!=built.sources.end()) {
              if(hash_bytes(existing->read())!=hash_bytes(*bytes)) fail(destination,0,"Authored source changed while importing; retry after completing edits.");
              // Includes newly authored local MTL/texture dependencies.
              continue;
            }
            const auto old=snapshot_originals.find(path);
            if(old==snapshot_originals.end()) fail(destination,0,"Source snapshot collides with an unrelated project file.");
            if(old->second==hash_bytes(*bytes)) continue;
            // Source bytes selected from the snapshot are already the authored
            // version. An external-origin rebuild may update only unedited copies.
            const auto prior=std::find_if(previous["sources"].begin(),previous["sources"].end(),[&](const Json &entry){return entry.at("snapshot")==path;});
            if(prior==previous["sources"].end() || prior->at("sha256")!=old->second)
              fail(destination,0,"Source snapshot was edited and cannot be overwritten by another source; reimport the local snapshot instead.");
            staging.tree->write("new/"+path,*bytes);
            operations.push_back({path,bytes.get(),old->second,true});
          } else {
            staging.tree->write("new/"+path,*bytes);
            operations.push_back({path,bytes.get(),{},false});
          }
        }
        provenance["authentication"]=authenticate(key,provenance);
        const auto provenance_bytes=provenance.dump(2)+"\n";
        staging.tree->write("new/"+provenance_path,provenance_bytes);
        // The same frozen decoder as the editor/player validates all emitted
        // materials and textures, including unused MTL entries, before publish.
        ProjectAssets validation(staged_root);
        try {
          std::vector<std::shared_ptr<const MaterialAsset3D>> validated_materials;
          validated_materials.reserve(built.material_count);
          for(const auto &[path,bytes] : built.generated) {
            (void)bytes;
            if(ends_with(path,".material.json")) validated_materials.push_back(validation.material3d(path));
            else if(ends_with(path,".skel.json")) validation.skeleton3d(path);
            else if(ends_with(path,".anim3d.json")) validation.animation3d(path);
          }
          validation.mesh3d(mesh);
        } catch(const ProjectAssetError &error) {
          const auto origin=built.origins.find(error.path);
          if(origin==built.origins.end()) throw;
          const auto &detail=origin->second;
          fail(detail.file,detail.line,std::string(error.what())+(detail.message.empty()?std::string{}:" Texture: "+detail.message));
        }
        // Publish dependency/source files first, mesh next, provenance last.
        const auto mesh_operation=std::find_if(operations.begin(),operations.end(),[&](const Publication &op){return op.path==mesh;});
        const auto final_mesh=*mesh_operation;
        operations.erase(mesh_operation); operations.push_back(final_mesh);
        operations.push_back({provenance_path,&provenance_bytes,reimport?hash_bytes(provenance_original):std::string{},reimport});
        for(const auto &operation : operations) {
          const auto destination=root/fs::u8path(operation.path);
          if(destination==staging.directory || path_inside(staging.directory,destination) || path_inside(destination,staging.directory))
            fail(destination,0,"Output overlaps the transaction staging directory; choose a different output path.");
        }
        result.mesh_path=mesh; result.provenance_path=provenance_path;
        publish(project,staging,operations,options);
        result.success=true;
      } catch(const ImportFailure &error) {
        result.diagnostics.push_back({error.file,error.line,error.what()});
      } catch(const ProjectAssetError &error) {
        result.diagnostics.push_back({fs::u8path(error.path),0,error.what()});
      } catch(const std::exception &error) {
        result.diagnostics.push_back({diagnostic_file,0,error.what()});
      }
      if(!result.success) { result.mesh_path.clear(); result.provenance_path.clear(); result.related_files.clear(); }
      return result;
    }
  }
  ModelImportTransform recorded_model_import_transform(const fs::path &root,std::string_view mesh) {
    try {
      const auto record=Json::parse(read_file(root/fs::u8path(std::string(mesh)+".import.json")));
      return recorded_transform(record,root);
    } catch(const std::exception &) {
      return {};
    }
  }
  bool is_model_import_source(const fs::path &source) {
    const auto extension=lower_extension(source);
    return std::find(model_import_extensions.begin(),model_import_extensions.end(),extension)!=model_import_extensions.end();
  }
  ModelImportResult import_model(const fs::path &source,const fs::path &root,std::string_view mesh,const ModelImportOptions &options) {
    return execute(source,root,mesh,false,options);
  }
  ModelImportResult reimport_model(const fs::path &root,std::string_view mesh,const fs::path &source,const ModelImportOptions &options) {
    return execute(source,root,mesh,true,options);
  }
}
