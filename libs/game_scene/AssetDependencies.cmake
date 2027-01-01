# Shared by the scene runtime and the editor that authors its assets.
include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

FetchContent_Declare(nlohmann_json
    # v3.12.0. The release's header archive is 115 KB; the source archive of the same commit is 9.7 MB, mostly tests.
    URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
    DOWNLOAD_NAME nlohmann-json.tar.xz
    URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa)
FetchContent_Declare(stb
    # Only this header is used, by the runtime and the editor.
    URL https://raw.githubusercontent.com/nothings/stb/f0569113c93ad095470c54bf34a17b36646bbbb5/stb_image.h
    DOWNLOAD_NO_EXTRACT TRUE
    URL_HASH SHA256=594c2fe35d49488b4382dbfaec8f98366defca819d916ac95becf3e75f4200b3)
