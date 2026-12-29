if [ ! -f vs/sdl/include/SDL_net.h ]; then
    curl -L https://github.com/libsdl-org/SDL/releases/download/release-2.28.5/SDL2-devel-2.28.5-VC.zip -o SDL2.zip
    curl -L https://github.com/libsdl-org/SDL_image/releases/download/release-2.8.12/SDL2_image-devel-2.8.12-VC.zip -o SDL2_image.zip
    curl -L https://github.com/libsdl-org/SDL_net/releases/download/release-2.2.0/SDL2_net-devel-2.2.0-VC.zip -o SDL2_net.zip

    # windows-latest no longer ships unzip. 7z is preinstalled there; PowerShell Expand-Archive is
    # the fallback, and unzip covers other hosts. All of them overwrite existing files.
    extract() {
        if command -v 7z > /dev/null 2>&1; then
            7z x -y -o"$2" "$1" > /dev/null
        elif command -v powershell > /dev/null 2>&1; then
            powershell -NoProfile -Command "Expand-Archive -Force -LiteralPath '$(cygpath -w "$1")' -DestinationPath '$(cygpath -w "$2")'"
        else
            mkdir -p "$2" && unzip -o "$1" -d "$2"
        fi
    }

    extract SDL2.zip vs/sdl
    extract SDL2_image.zip vs/sdl
    extract SDL2_net.zip vs/sdl

    # move dirs up
    mv vs/sdl/SDL2-2.28.5/* vs/sdl
    cp -r vs/sdl/SDL2_image-2.8.12/* vs/sdl
    cp -r vs/sdl/SDL2_net-2.2.0/* vs/sdl
fi
