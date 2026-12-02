#!/bin/bash
set -e

PKG_NAME="ipch"
VERSION="1.5.0"
RELEASE="1"
ARCH="$(uname -m)"
SUSE_ROOT="$(pwd)/suse_build"

echo "=== 1. Compilando o IPCH ==="
make clean
make

echo "=== 2. Preparando estrutura RPM (openSUSE) ==="
rm -rf "$SUSE_ROOT"
mkdir -p "$SUSE_ROOT"/{BUILD,BUILDROOT,RPMS,SOURCES,SPECS,SRPMS}

DEST_DIR="$SUSE_ROOT/BUILDROOT/${PKG_NAME}-${VERSION}-${RELEASE}.${ARCH}"
mkdir -p "$DEST_DIR"
make install DESTDIR="$DEST_DIR" PREFIX="/usr"

mkdir -p "$DEST_DIR/usr/share/icons/hicolor/256x256/apps"
mkdir -p "$DEST_DIR/usr/share/ipch"

if [ -f ipch.png ]; then
    cp ipch.png "$DEST_DIR/usr/share/icons/hicolor/256x256/apps/"
fi

for ref_dir in Papirus Oxylite; do
    if [ -d "$ref_dir" ]; then
        cp -r "$ref_dir" "$DEST_DIR/usr/share/ipch/"
    fi
done

cat <<EOF > "$SUSE_ROOT/SPECS/${PKG_NAME}.spec"
%global debug_package %{nil}

Name:           ${PKG_NAME}
Version:        ${VERSION}
Release:        ${RELEASE}
Summary:        Icon Pack Creator Helper (IPCH)
License:        GPL-3.0-or-later
Requires:       gtk3, gdk-pixbuf, zip, unzip
Recommends:     gdk-pixbuf-loader-rsvg, gimp

%description
Criador e gerenciador de pacotes de icones Linux (Freedesktop)
com redimensionamento de imagens via GdkPixbuf e projetos em .ZIP.

%install
# Arquivos já preparados em BUILDROOT

%files
/usr/bin/ipch
/usr/share/applications/ipch.desktop
/usr/share/icons/hicolor/256x256/apps/ipch.png
/usr/share/ipch
EOF

echo "=== 3. Construindo arquivo .rpm (openSUSE) ==="
rpmbuild --define "_topdir $SUSE_ROOT" --buildroot "$DEST_DIR" -bb "$SUSE_ROOT/SPECS/${PKG_NAME}.spec"

cp "$SUSE_ROOT/RPMS/${ARCH}/${PKG_NAME}-${VERSION}-${RELEASE}"*.rpm .
echo "=== Concluído! Pacote .rpm gerado na pasta atual. ==="