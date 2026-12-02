#!/bin/bash
set -e

PKG_NAME="ipch"
VERSION="1.5.0"
ARCH_DIR="arch_build"

echo "=== 1. Compilando o IPCH ==="
make clean
make

echo "=== 2. Preparando PKGBUILD ==="
rm -rf "$ARCH_DIR"
mkdir -p "$ARCH_DIR"

cat <<EOF > "$ARCH_DIR/PKGBUILD"
pkgname=${PKG_NAME}
pkgver=${VERSION}
pkgrel=1
pkgdesc="Icon Pack Creator Helper (IPCH) - Criador e editor de pacotes de icones Linux"
arch=('x86_64' 'aarch64')
license=('GPL3')
depends=('gtk3' 'gdk-pixbuf2' 'librsvg' 'zip' 'unzip')
optdepends=('gimp: editar icones externamente' 'inkscape: editar icones vetoriais')

package() {
    cd "${srcdir}/../.."
    make install DESTDIR="\${pkgdir}" PREFIX="/usr"

    install -dm755 "\${pkgdir}/usr/share/icons/hicolor/256x256/apps"
    install -dm755 "\${pkgdir}/usr/share/ipch"

    if [ -f ipch.png ]; then
        install -m644 ipch.png "\${pkgdir}/usr/share/icons/hicolor/256x256/apps/ipch.png"
    fi

    for ref_dir in Papirus Oxylite; do
        if [ -d "\$ref_dir" ]; then
            cp -r "\$ref_dir" "\${pkgdir}/usr/share/ipch/"
        fi
    done
}
EOF

echo "=== 3. Construindo pacote Arch (.pkg.tar.zst) ==="
(cd "$ARCH_DIR" && makepkg -f)
cp "$ARCH_DIR"/*.pkg.tar.* .

echo "=== Concluído! Pacote Arch copiado para a pasta atual. ==="