#!/bin/bash
set -e

echo "=== 1. Compilando o IPCH ==="
make clean
make

echo "=== 2. Preparando estrutura AppDir ==="
rm -rf AppDir
mkdir -p AppDir/usr/bin
mkdir -p AppDir/usr/share/applications
mkdir -p AppDir/usr/share/icons/hicolor/256x256/apps
mkdir -p AppDir/usr/share/ipch

cp ipch AppDir/usr/bin/
cp ipch.desktop AppDir/usr/share/applications/

if [ -f ipch.png ]; then
    cp ipch.png AppDir/usr/share/icons/hicolor/256x256/apps/
    cp ipch.png AppDir/ipch.png
fi

# Empacota as pastas locais de referência Papirus e Oxylite se estiverem na raiz do projeto
for ref_dir in Papirus Oxylite; do
    if [ -d "$ref_dir" ]; then
        cp -r "$ref_dir" AppDir/usr/share/ipch/
    fi
done

# Empacota zip e unzip para abrir/salvar projetos .zip
for tool in zip unzip; do
    if command -v "$tool" >/dev/null 2>&1; then
        cp "$(command -v "$tool")" AppDir/usr/bin/
    else
        echo "AVISO: '$tool' não encontrado no sistema; instale-o para incluí-lo no AppImage."
    fi
done

# Cria AppRun garantindo PATH e loaders do GdkPixbuf dentro do AppDir
cat << 'EOF' > AppDir/AppRun
#!/bin/bash
HERE="$(dirname "$(readlink -f "${0}")")"
export APPDIR="$HERE"
export PATH="${HERE}/usr/bin:${PATH}"
export XDG_DATA_DIRS="${HERE}/usr/share:${XDG_DATA_DIRS:-/usr/local/share:/usr/share}"

PIXBUF_DIR="$(find "${HERE}/usr/lib" -type d -name "loaders" -path "*gdk-pixbuf*" 2>/dev/null | head -n 1)"
if [ -n "$PIXBUF_DIR" ]; then
    export GDK_PIXBUF_MODULEDIR="$PIXBUF_DIR"
    CACHE_FILE="$(dirname "$PIXBUF_DIR")/loaders.cache"
    if [ -f "$CACHE_FILE" ]; then
        export GDK_PIXBUF_MODULE_FILE="$CACHE_FILE"
    fi
fi

exec "${HERE}/usr/bin/ipch" "$@"
EOF
chmod +x AppDir/AppRun

echo "=== 3. Baixando linuxdeploy ==="
if [ ! -f linuxdeploy-x86_64.AppImage ]; then
    wget -q https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage
    chmod +x linuxdeploy-x86_64.AppImage
fi

echo "=== 4. Gerando o .AppImage ==="
export OUTPUT="Icon_Pack_Creator_Helper-x86_64.AppImage"
./linuxdeploy-x86_64.AppImage --appdir AppDir --output appimage

echo "=== Concluído! Arquivo gerado: $OUTPUT ==="
