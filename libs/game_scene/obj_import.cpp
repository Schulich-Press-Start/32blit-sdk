#include "obj_import.hpp"
#include "project_assets.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cerrno>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <memory>
#include <map>
#include <numeric>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>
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

namespace sdk {
  namespace {
    namespace fs = std::filesystem;
    using Json = nlohmann::json;
    struct IncompleteMove : std::runtime_error { using std::runtime_error::runtime_error; };
    constexpr size_t file_limit = ProjectAssets::asset_limit;
    constexpr std::string_view mesh_suffix = ".mesh.json";

    struct ImportFailure : std::runtime_error {
      fs::path file;
      size_t line;
      ImportFailure(fs::path file, size_t line, std::string message)
        : std::runtime_error(std::move(message)), file(std::move(file)), line(line) {}
    };
    [[noreturn]] void fail(const fs::path &file, size_t line, const std::string &message) {
      throw ImportFailure(file, line, message);
    }
    bool ends_with(std::string_view value, std::string_view suffix) {
      return value.size() >= suffix.size() && value.substr(value.size() - suffix.size()) == suffix;
    }
    bool inside(const fs::path &root, const fs::path &path) {
      const auto relative = path.lexically_relative(root);
      return !relative.empty() && !relative.has_root_path() && *relative.begin() != "..";
    }
    fs::path relative_path(std::string_view text, const fs::path &file = {}, size_t line = 0) {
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
    fs::path project_file(const fs::path &root, std::string_view relative) {
      const auto path = root / relative_path(relative);
      if(!inside(root, fs::weakly_canonical(path))) fail(path, 0, "Path escapes the project through a link.");
      for(auto parent = path; parent != root && !parent.empty(); parent = parent.parent_path()) {
        const auto status = fs::symlink_status(parent);
        if(fs::is_symlink(status)) fail(parent, 0, "Import destinations must not be symbolic links.");
      }
      const auto status = fs::symlink_status(path);
      if(fs::exists(status) && !fs::is_regular_file(status)) fail(path, 0, "Expected a regular file, not a directory or link.");
      return path;
    }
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
      OBJECT_ATTRIBUTES attributes{sizeof(OBJECT_ATTRIBUTES),parent,&text,0x40,nullptr,nullptr}; // OBJ_CASE_INSENSITIVE
      IO_STATUS_BLOCK status{};
      HANDLE result=INVALID_HANDLE_VALUE;
      constexpr ULONG no_follow=0x00200000,synchronous=0x00000020,directory_file=0x00000001,ordinary_file=0x00000040;
      const auto code=open(&result,access|SYNCHRONIZE,&attributes,&status,nullptr,FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ|FILE_SHARE_WRITE|(directory?0:FILE_SHARE_DELETE),create?2:1, // FILE_CREATE / FILE_OPEN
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
    std::string ownership_key(SecureTree &project,const ObjImportOptions &options,bool allow_create) {
      auto path=options.trusted_state_directory.empty()?default_state_directory():options.trusted_state_directory;
      if(!path.is_absolute()) fail(path,0,"Ownership-state directory must be absolute and outside the imported project.");
      path=path.lexically_normal();
      const auto resolved=fs::weakly_canonical(path);
      const auto &project_path=project.root->path;
      if(resolved==project_path || inside(project_path,resolved) || inside(resolved,project_path))
        fail(path,0,"Ownership-state directory must be separate from, not inside/above, the imported project; do not ship the private key.");
      if(!allow_create && !fs::exists(path))
        fail(path,0,"No trusted ownership key exists for this user/workstation. Import the OBJ to a new output path; foreign/unsigned ownership is never accepted.");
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

    struct Vec {
      double x=0,y=0,z=0;
      Vec operator+(Vec b) const { return {x+b.x,y+b.y,z+b.z}; }
      Vec operator-(Vec b) const { return {x-b.x,y-b.y,z-b.z}; }
      Vec operator*(double s) const { return {x*s,y*s,z*s}; }
    };
    double dot(Vec a, Vec b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
    Vec cross(Vec a, Vec b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
    double length(Vec v) { return std::sqrt(dot(v,v)); }
    Vec unit(Vec v, const fs::path &file, size_t line) {
      const auto scale=std::max({std::abs(v.x),std::abs(v.y),std::abs(v.z)});
      if(!std::isfinite(scale) || scale==0) fail(file,line,"Degenerate geometry or zero/cancelling normal; repair the source mesh.");
      const Vec scaled{v.x/scale,v.y/scale,v.z/scale};
      return scaled*(1/length(scaled));
    }
    struct Corner { int position=-1, uv=-1, normal=-1; };
    struct Face {
      std::vector<Corner> corners;
      std::vector<std::array<size_t,3>> triangles;
      Vec normal;
      uint32_t smoothing=0;
      size_t primitive=0,line=0;
    };
    struct Primitive { std::string name,material; std::vector<uint32_t> indices; };
    struct Material {
      std::array<int,3> color{{255,255,255}};
      fs::path texture,file;
      size_t line=0;
    };
    struct Source { std::shared_ptr<const std::string> bytes; };
    struct Model {
      fs::path obj,source_root;
      std::vector<Vec> positions,uvs,normals;
      std::vector<Face> faces;
      std::vector<Primitive> primitives;
      std::map<std::string,Material> materials;
      std::map<fs::path,Source> sources;
      std::vector<ObjImportDiagnostic> diagnostics;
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
    const std::string &source(Model &model, const fs::path &file) {
      const auto canonical=fs::canonical(file);
      if(!inside(model.source_root,canonical)) fail(file,0,"Dependency resolves outside the OBJ source directory.");
      const auto found=model.sources.find(canonical);
      if(found!=model.sources.end()) return *found->second.bytes;
      return *model.sources.emplace(canonical,Source{std::make_shared<const std::string>(read_file(canonical))}).first->second.bytes;
    }
    fs::path dependency(Model &model, const fs::path &owner, std::string_view text, size_t line) {
      const auto path=owner.parent_path()/relative_path(text,owner,line);
      for(auto component=path;component!=model.source_root && !component.empty();component=component.parent_path())
        if(fs::is_symlink(fs::symlink_status(component))) fail(owner,line,"Symbolic-link dependencies cannot be snapshotted safely; use regular source files.");
      if(!fs::is_regular_file(path)) fail(owner,line,"Missing dependency: "+path.u8string());
      const auto canonical=fs::canonical(path);
      if(!inside(model.source_root,canonical)) fail(owner,line,"Dependency escapes the OBJ source directory.");
      source(model,canonical);
      return canonical;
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
    void read_mtl(Model &model, const fs::path &file) {
      Material *current=nullptr;
      lines(source(model,file),file,[&](const std::vector<std::string> &p,size_t line) {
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
          current->texture=dependency(model,file,p[1],line);
          current->line=line;
          auto ext=current->texture.extension().u8string();
          std::transform(ext.begin(),ext.end(),ext.begin(),[](unsigned char c){return char(std::tolower(c));});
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
    Model read_obj(const fs::path &input) {
      Model model;
      if(fs::is_symlink(fs::symlink_status(input))) fail(input,0,"Choose the regular OBJ source file rather than a symbolic link.");
      model.obj=fs::canonical(input); model.source_root=model.obj.parent_path();
      const auto &bytes=source(model,model.obj);
      std::string object,group,material;
      uint32_t smoothing=0;
      std::set<fs::path> libraries;
      size_t remaining_indices=196605;
      lines(bytes,model.obj,[&](const std::vector<std::string> &p,size_t line) {
        const auto &op=p[0];
        if(op=="v" || op=="vt" || op=="vn") {
          const size_t minimum=op=="vt"?2:4,maximum=op=="vn"?4:op=="vt"?4:5;
          if(p.size()<minimum || p.size()>maximum) fail(model.obj,line,"Unsupported "+op+" attribute count (vertex colors are unsupported).");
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
            model.primitives.push_back({name,material,{}});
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
            const auto file=dependency(model,model.obj,p[i],line);
            if(libraries.insert(file).second) read_mtl(model,file);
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

    struct Built {
      std::map<std::string,std::shared_ptr<const std::string>> generated;
      std::map<std::string,std::shared_ptr<const std::string>> snapshots;
      Json sources=Json::array();
      std::string snapshot_obj;
      std::vector<ObjImportDiagnostic> diagnostics;
      std::map<std::string,ObjImportDiagnostic> origins;
      size_t material_count=0;
    };
    Built build(const fs::path &input,const std::string &mesh,const std::string &asset_dir,const std::string &source_dir) {
      auto model=read_obj(input);
      Built result;
      result.material_count=model.materials.size();
      result.origins.emplace(mesh,ObjImportDiagnostic{model.obj,0,{}});
      result.diagnostics=std::move(model.diagnostics);
      std::map<std::string,std::string> materials;
      std::map<fs::path,std::string> textures;
      for(const auto &[name,material] : model.materials) {
        const std::string path=asset_dir+"/m"+std::to_string(materials.size())+".material.json";
        Json descriptor={{"version",1},{"color",material.color}};
        result.origins.emplace(path,ObjImportDiagnostic{material.file,material.line,{}});
        if(!material.texture.empty()) {
          auto found=textures.find(material.texture);
          if(found==textures.end()) {
            std::string ext=material.texture.extension().u8string();
            std::transform(ext.begin(),ext.end(),ext.begin(),[](unsigned char c){return char(std::tolower(c));});
            const std::string texture=asset_dir+"/t"+std::to_string(textures.size())+ext;
            found=textures.emplace(material.texture,texture).first;
            result.generated.emplace(texture,model.sources.at(material.texture).bytes);
            result.origins.emplace(texture,ObjImportDiagnostic{material.file,material.line,material.texture.u8string()});
          }
          descriptor["texture"]=found->second;
        }
        materials.emplace(name,path);
        result.generated.emplace(path,std::make_shared<const std::string>(descriptor.dump()+"\n"));
      }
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
      Json vertices=Json::array(),primitives=Json::array();
      using Key=std::tuple<int,int,int,uint32_t,size_t>;
      std::map<Key,uint32_t> unique;
      for(size_t f=0;f<model.faces.size();++f) {
        const auto &face=model.faces[f];
        auto &indices=model.primitives[face.primitive].indices;
        for(const auto &triangle : face.triangles) {
          for(const auto i : triangle) {
            const auto &c=face.corners[i];
            const Key key{c.position,c.uv,c.normal,c.normal<0?face.smoothing:0,c.normal<0 && !face.smoothing?f:0};
            auto found=unique.find(key);
            if(found==unique.end()) {
              if(vertices.size()==65535) fail(model.obj,face.line,"Mesh exceeds 65535 vertices after UV/normal seams; split the source mesh.");
              const Vec position=model.positions[c.position],uv=c.uv>=0?model.uvs[c.uv]:Vec{};
              const Vec normal=c.normal>=0?model.normals[c.normal]:face.smoothing?unit(smoothed.at({c.position,face.smoothing}),model.obj,face.line):face.normal;
              found=unique.emplace(key,static_cast<uint32_t>(vertices.size())).first;
              vertices.push_back({float(position.x),float(position.y),float(position.z),float(normal.x),float(normal.y),float(normal.z),float(uv.x),float(uv.y)});
            }
            indices.push_back(found->second);
          }
        }
      }
      for(auto &primitive : model.primitives) {
        Json descriptor={{"name",primitive.name},{"indices",std::move(primitive.indices)}};
        if(!primitive.material.empty()) descriptor["material"]=materials.at(primitive.material);
        primitives.push_back(std::move(descriptor));
      }
      result.generated.emplace(mesh,std::make_shared<const std::string>(Json{{"version",1},{"vertices",std::move(vertices)},{"primitives",std::move(primitives)}}.dump()+"\n"));
      for(const auto &[file,entry] : model.sources) {
        const auto relative=file.lexically_relative(model.source_root).generic_u8string();
        const auto snapshot=source_dir+"/"+relative;
        result.snapshots.emplace(snapshot,entry.bytes);
        result.sources.push_back({{"original",file.u8string()},{"snapshot",snapshot},{"sha256",hash_bytes(*entry.bytes)}});
        if(file==model.obj) result.snapshot_obj=snapshot;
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
          try { remove_directory(tree->root); } catch(...) { /* Unknown/concurrent files are left intact. */ }
        }
      }
    };
    struct Publication {
      std::string path;
      const std::string *bytes=nullptr;
      std::string expected;
      bool has_original=false;
    };
    void publish(SecureTree &project,Staging &staging,const std::vector<Publication> &files,const ObjImportOptions &options) {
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
        if(options.checkpoint) options.checkpoint(ObjImportCheckpoint::ParentsPinned,{});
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
            if(options.checkpoint) options.checkpoint(ObjImportCheckpoint::FilePublished,file.path);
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
               (name.front()=='t' && (name.substr(suffix)==".png" || name.substr(suffix)==".jpg" || name.substr(suffix)==".jpeg"))))
            fail(file,0,"Provenance claims a non-canonical importer-generated filename; import to a new output path.");
        }
        if(hash.size()!=64 || hash.find_first_not_of("0123456789abcdef")!=hash.npos || !result.emplace(path,hash).second)
          fail(file,0,"Invalid or duplicate owned-file hash.");
      }
      if(!result.count(mesh)) fail(file,0,"Provenance does not own its mesh descriptor.");
      return result;
    }
    ObjImportResult execute(const fs::path &requested_source,const fs::path &requested_root,std::string_view requested_mesh,bool reimport,const ObjImportOptions &options) {
      ObjImportResult result;
      fs::path diagnostic_file=requested_source;
      try {
        const auto root=fs::canonical(requested_root);
        if(!fs::is_directory(root)) fail(root,0,"Expected an existing project root directory.");
        const auto mesh=relative_path(requested_mesh).generic_u8string();
        if(mesh.size()>63 || !ends_with(mesh,mesh_suffix) || fs::u8path(mesh).filename().u8string().size()<=mesh_suffix.size())
          fail(root/fs::u8path(mesh),0,"Output must be a named .mesh.json path of at most 63 UTF-8 bytes.");
        output_namespace(mesh,root); // Before key creation, staging or any output write.
        SecureTree project(root);
        const auto provenance_path=mesh+".import.json";
        const auto provenance_file=root/fs::u8path(provenance_path);
        diagnostic_file=provenance_file;
        const auto identifier=hash_bytes(mesh).substr(0,16);
        const auto asset_dir="assets/obj/i"+identifier,source_dir="sources/obj/i"+identifier;
        std::map<std::string,std::string> originals,snapshot_originals;
        std::string provenance_original;
        Json previous;
        std::string key;
        fs::path input=requested_source;
        if(reimport) {
          const auto sidecar=project.file(provenance_path,false,false);
          if(!sidecar) fail(provenance_file,0,"Import provenance is missing; import to a new output path.");
          provenance_original=sidecar->read();
          try { previous=Json::parse(provenance_original); }
          catch(const Json::exception &) {
            fail(provenance_file,0,"Invalid/unauthenticated import provenance; import the OBJ to a new output path. No files were changed.");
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
          if(snapshot.compare(0,source_dir.size()+1,source_dir+"/")!=0) fail(provenance_file,0,"Invalid OBJ source snapshot path.");
          const auto local=project_file(root,snapshot);
          const auto original_project=previous.value("original_source_project",std::string{});
          const auto original=original_project.empty()?fs::u8path(previous.at("original_source").get<std::string>()):project_file(root,original_project);
          if(input.empty()) input=edited_snapshot || previous.value("source_mode",std::string{})=="snapshot" || !fs::is_regular_file(original)?local:original;
          else if(edited_snapshot && fs::weakly_canonical(input)!=fs::weakly_canonical(local))
            fail(local,0,"Local source snapshots were edited. Reimport them without an override, or preserve/revert those edits before replacing the source.");
        } else if(project.file(provenance_path,false,false)) fail(provenance_file,0,"Import provenance already exists; reimport or choose a different output path.");
        diagnostic_file=input;
        if(input.empty()) fail(input,0,"Choose an OBJ source file.");
        auto extension=input.extension().u8string();
        std::transform(extension.begin(),extension.end(),extension.begin(),[](unsigned char c){return char(std::tolower(c));});
        if(extension!=".obj") fail(input,0,"Source must be a static .obj file.");
        auto built=build(input,mesh,asset_dir,source_dir);
        result.diagnostics=std::move(built.diagnostics);
        for(const auto &entry : built.generated) output_namespace(entry.first,root);
        for(const auto &entry : built.snapshots) output_namespace(entry.first,root);
        if(key.empty()) key=ownership_key(project,options,true);
        Staging staging(project);
        const auto staged_root=staging.directory/"new";
        for(const auto &[path,bytes] : built.generated) staging.tree->write("new/"+path,*bytes);
        const auto canonical_source=fs::canonical(input);
        Json provenance={{"version",2},{"importer","sdk-static-obj"},{"mesh",mesh},
                         {"original_source",canonical_source.u8string()},{"source_snapshot",built.snapshot_obj},
                         {"sources",built.sources},{"owned",Json::array()}};
        provenance["original_source_project"]=inside(root,canonical_source)?canonical_source.lexically_relative(root).generic_u8string():std::string{};
        provenance["source_mode"]=inside(root/fs::u8path(source_dir),canonical_source)?"snapshot":"original";
        // Keep the external origin when intentionally rebuilding editable local
        // snapshots, so an unchanged snapshot still has its original provenance.
        if(reimport && inside(root/fs::u8path(source_dir),canonical_source)) {
          provenance["original_source"]=previous.at("original_source");
          provenance["original_source_project"]=previous.value("original_source_project",std::string{});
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
              return entry.at("snapshot")==path && fs::u8path(entry.at("original").get<std::string>())==fs::canonical(destination);
            });
            if(authored!=built.sources.end()) {
              if(hash_bytes(existing->read())!=hash_bytes(*bytes)) fail(destination,0,"Authored source changed while importing; retry after completing edits.");
              continue; // Includes newly authored local MTL/texture dependencies.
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
          if(destination==staging.directory || inside(staging.directory,destination) || inside(destination,staging.directory))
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
  ObjImportResult import_obj(const fs::path &source,const fs::path &root,std::string_view mesh,const ObjImportOptions &options) {
    return execute(source,root,mesh,false,options);
  }
  ObjImportResult reimport_obj(const fs::path &root,std::string_view mesh,const fs::path &source,const ObjImportOptions &options) {
    return execute(source,root,mesh,true,options);
  }
}
