# Icon-Pack-Creator-Helper
GTK 3 program to create and edit icon packs for Debian based Linux distributions.

Reason to vibe code this app was born because of a need to edit an icon pack with wrong images for multiple resolutions. I know how to code programs, but due to mental health issues I handled this job to AI.

The app uses GdkPixbuf to resize icons in a range of 1024x1024 to 256x256 to smaller sizes. It shows the folders to be made, the icons listed on the 2 available icon packs (Papirus and Oxylite), the preview of the icons in 8x8, 16x16, 22x22, 32x32, 48x48, 64x64 e 128.

You can Edit an existing Icon Pack from the source folder, open a .zip containing an Icon Pack and Save the .zip to edit later

## Build from Source
Check and install missing dependencies

### Debian 13+/Ubuntu 24.04+/Linux Mint 22.3+
```bash
sudo apt update && sudo apt install -y build-essential pkg-config dpkg-dev libgtk-3-dev libgdk-pixbuf-2.0-dev librsvg2-common zip unzip wget
```
after checking everything, open the terminal where you downloaded/cloned the source and run
```bash
chmod +x build_deb.sh
./build_deb.sh
```
then run the generated .deb.

### Fedora/Nobara/Ultramarine
```bash
sudo dnf install -y gcc make pkg-config rpm-build gtk3-devel gdk-pixbuf2-devel librsvg2 zip unzip wget
```
after checking , run
```bash
chmod +x build_fedora.sh
./build_fedora.sh
```
run the .rpm

### Arch Linux/CachyOS/Manjaro
```bash
sudo pacman -S --needed base-devel pkg-config gtk3 gdk-pixbuf2 librsvg zip unzip wget
```
after checking, run
```bash
chmod +x build_arch.sh
./build_arch.sh
sudo pacman -U ./ipch-*.pkg.tar.zst
```
run typing _ipch_ in terminal/lançador or open in your menu.

### openSuse/RegataOS/Linux Kamarada
```bash
sudo zypper install -y gcc make pkg-config rpm-build gtk3-devel gdk-pixbuf-devel gdk-pixbuf-loader-rsvg zip unzip wget
```
after checking, run
```bash
chmod +x build_suse.sh
./build_suse.sh
``` 
run the .rpm

## App Image

You can also run the .appimage if you have _libfuse2_ installed.

To install it run
### Ubuntu 24.04+/Linux Mint22.3+
```bash
sudo apt update && sudo apt install libfuse2t64
```
### Debian 13+
Download the previous stable .deb from _http://ftp.us.debian.org/debian/pool/main/f/fuse/libfuse2_2.9.9-6+b1_amd64.deb_ and run

### Fedora/Nobara/Ultramarine/RHEL
```bash
sudo dnf install fuse-libs
```
### openSuse/RegataOS/Linux Kamarada
```bash
sudo zypper install libfuse2 fuse

```
### Arch Linux/CachyOS/Manjaro
```bash
sudo pacman -S fuse2
```
Download the Icon_Pack_Creator_Helper-x86_64.appimage
Open the terminal where you downloaded it and run
```bash
chmod +x Icon_Pack_Creator_Helper-x86_64.appimage
```

Or run with Gear Lever

<a href="https://flathub.org/apps/details/it.mijorus.gearlever" align="center">
  <img width="240" src="https://flathub.org/api/badge?svg&locale=en" alt="Get it on Flathub">
</a>

Notice
> Tested only on Linux Mint 22.3
> Bugs may happen since it is vibe coded
> It was made with Google Gemini, FireAlpaca (Icon) and rage against my own weakness.

## Credits
Oxylite Icon Theme from mx-2 repo
https://github.com/mx-2/oxylite-icon-theme

Papirus Icon Theme from linux-mint repo
https://github.com/PapirusDevelopmentTeam/papirus-icon-theme

Icon Explorer for the Preview Reference
https://flathub.org/en/apps/org.kde.iconexplorer

You are free to update or fork the code under the GPL-3 license.
