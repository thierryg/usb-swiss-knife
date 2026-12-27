# Installation

## Automatic installation

```bash
scripts/install.sh
```

Run the script as a regular user. It calls `sudo` or `doas` only for the steps that need it.

1. It detects the distribution, the desktop environment, the session, the compiler, CMake and Qt (`--detect` shows
   the result and stops).
2. It lists the missing packages and asks before it installs them.
3. It builds the program in a temporary directory, with a number of jobs that fits the memory.
4. It installs the files in `/usr/local` and the polkit policy in `/usr/share/polkit-1/actions`.
5. It shows the programs that are still missing.

| Option | Effect |
|---|---|
| `--prefix DIR` | Another directory than `/usr/local` |
| `--minimal` | Without forensic tools, telephones, printers, GParted and GNOME Disks |
| `--no-deps` | Installs no package |
| `--deps-only` | Installs the packages, then stops |
| `--with-tests` | Runs the tests before the installation |
| `--yes` | Accepts the default answers |
| `--dry-run` | Shows the commands |

## Distributions

| Family | Distributions | Notes |
|---|---|---|
| Debian | Debian 12, Ubuntu 22.04, Linux Mint 21 and later | `apt` |
| Fedora | Fedora, RHEL 9, Rocky Linux, AlmaLinux and later | On RHEL and its rebuilds, the script enables CodeReady Builder (CRB) and EPEL. Some tools do not exist there: the program reports them and works without them. |
| Gentoo | Gentoo | USE flags in `/etc/portage/package.use/usb-swiss-knife` |

## Dependencies

| Group | Debian | Fedora | Purpose |
|---|---|---|---|
| Build | `g++` 12+, `cmake`, `qt6-base-dev`, `qt6-svg-dev`, `qt6-tools-dev`, `libarchive-dev`, `libssl-dev`, `libudev-dev` | `gcc-c++`, `cmake`, `qt6-qtbase-devel`, `qt6-qtsvg-devel`, `qt6-qttools-devel`, `libarchive-devel`, `openssl-devel`, `systemd-devel` | Compilation |
| Base | `polkitd`, `udisks2`, `usbutils` | `polkit`, `udisks2`, `usbutils` | Authentication, mounting |
| Storage | `fdisk`, `dosfstools`, `exfatprogs`, `ntfs-3g`, `e2fsprogs`, `btrfs-progs`, `xfsprogs`, `f2fs-tools`, `udftools`, `cryptsetup-bin`, `grub-pc-bin`, `wimtools`, `sg3-utils` | `util-linux`, `ntfsprogs`, `cryptsetup`, `grub2-pc-modules`, `wimlib-utils`, `sg3_utils`… | Formatting, encryption, boot, erasure |
| Forensics | `sleuthkit`, `testdisk` | same | Deleted files |
| Devices | `alsa-utils`, `cups-client`, `sane-utils`, `adb`, `libimobiledevice-utils`, `fwupd` | `alsa-utils`, `cups-client`, `sane-backends`, `android-tools`, `libimobiledevice-utils`, `fwupd` | Tests of the devices |
| Tools | `gparted`, `gnome-disk-utility` | same | Buttons of the page Drives |

The exact lists are in `scripts/lib/common.sh`. `usb-swiss-knife-cli doctor` shows what is missing.

The package `testdisk` also provides PhotoRec. The program does not call it: it is a complement for the formats that it does not
know.

## Removal

```bash
/usr/local/share/usb-swiss-knife/uninstall.sh
```

The installation records each action in `/var/lib/usb-swiss-knife-install/journal`. The removal reads it, then deletes
the files, the packages that were added, the USE flags, the repository that was enabled, the settings and the history.
A package that another program needs in the meantime is kept. `--keep-data` keeps the settings and `--keep-packages`
the packages.

## Manual installation

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
sudo cmake --install build
```

## Problems

| Problem | Solution |
|---|---|
| No window asks for the password | Start the polkit agent of the desktop, or use the command line in a terminal |
| Access to a serial port is refused | `sudo usermod -aG dialout $USER`, then log in again (`uucp` on Gentoo) |
| `C++ compiler does not provide std::expected` | Install GCC 12 or later, then `-DCMAKE_CXX_COMPILER=g++-12` |
| An Android telephone is `unauthorized` | Accept the key of the computer on the screen of the telephone |
| Standard buttons are in English | Install `qt6-translations-l10n`. Qt has no Indonesian translation. |
