#!/bin/bash
set -e

PKG_NAME="ipch"
VERSION="1.5.0"
RELEASE="1"
ARCH="$(uname -m)"
RPM_ROOT="$(pwd)/rpm_build"

echo "=== 1. Compilando o IPCH ==="
make clean
make

echo "=== 2. Preparando estrutura RPM ==="
rm -rf "$RPM_ROOT"
mkdir -p "$RPM_ROOT"/{BUILD,BUILDROOT,RPMS,SOURCES,SPECS,SRPMS}
mkdir -p "$RPM_ROOT/BUILDROOT/${PKG_NAME}-${VERSION}-${RELEASE}.${ARCH}"

DEST_DIR="$RPM_ROOT/BUILDROOT/${PKG_NAME}-${VERSION}-${RELEASE}.${ARCH}"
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

cat <<EOF > "$RPM_ROOT/SPECS/${PKG_NAME}.spec"
%global debug_package %{nil}

Name:           ${PKG_NAME}
Version:        ${VERSION}
Release:        ${RELEASE}%{?dist}
Summary:        Icon Pack Creator Helper (IPCH)
License:        GPL-3.0-or-later
Requires:       gtk3, gdk-pixbuf2, librsvg2, zip, unzip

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

echo "=== 3. Construindo arquivo .rpm ==="
rpmbuild --define "_topdir $RPM_ROOT" --buildroot "$DEST_DIR" -bb "$RPM_ROOT/SPECS/${PKG_NAME}.spec"

cp "$RPM_ROOT/RPMS/${ARCH}/${PKG_NAME}-${VERSION}-${RELEASE}"*.rpm .
echo "=== Concluído! Pacote .rpm gerado na pasta atual. ==="