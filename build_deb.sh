#!/bin/bash
set -e

PKG_NAME="ipch"
VERSION="1.5.0"
ARCH="$(dpkg --print-architecture)"
BUILD_DIR="pkg_build"

echo "=== 1. Compilando o IPCH ==="
make clean
make

echo "=== 2. Preparando estrutura do pacote .deb ==="
rm -rf "$BUILD_DIR"
mkdir -p "$BUILD_DIR/DEBIAN"
mkdir -p "$BUILD_DIR/usr/share/icons/hicolor/256x256/apps"
mkdir -p "$BUILD_DIR/usr/share/ipch"

make install DESTDIR="$(pwd)/$BUILD_DIR" PREFIX="/usr"

if [ -f ipch.png ]; then
    cp ipch.png "$BUILD_DIR/usr/share/icons/hicolor/256x256/apps/"
fi

for ref_dir in Papirus Oxylite; do
    if [ -d "$ref_dir" ]; then
        cp -r "$ref_dir" "$BUILD_DIR/usr/share/ipch/"
    fi
done

cat <<EOF > "$BUILD_DIR/DEBIAN/control"
Package: $PKG_NAME
Version: $VERSION
Section: graphics
Priority: optional
Architecture: $ARCH
Depends: libgtk-3-0, libgdk-pixbuf-2.0-0, librsvg2-common, zip, unzip
Recommends: webp-pixbuf-loader, gimp
Maintainer: Usuario Linux <usuario@exemplo.local>
Description: Icon Pack Creator Helper (IPCH)
 Criador e gerenciador de pacotes de icones Linux (Freedesktop)
 com redimensionamento de imagens via GdkPixbuf e projetos em .ZIP.
EOF

echo "=== 3. Construindo arquivo .deb ==="
dpkg-deb --build --root-owner-group "$BUILD_DIR" "${PKG_NAME}_${VERSION}_${ARCH}.deb"

echo "=== Concluido: ${PKG_NAME}_${VERSION}_${ARCH}.deb ==="
