<img src="data/icons/usb-swiss-knife.svg" width="96" alt="Logo of USB Swiss Knife">

# USB Swiss Knife

A toolbox for the USB devices of Linux computers: see them all, prepare and protect drives, recover lost
files, and test cameras, sound cards, printers, scanners, telephones and serial adapters.

![Devices](docs/images/devices.png)

## Functions

| Area | What it does |
|---|---|
| **Devices** | Complete tree like `lsusb -t`: hubs, ports, identifiers, type, speed, power, driver in use and drivers that support the device, descriptors |
| **Drives** | Format with every option of ten file systems (FAT32, exFAT, NTFS, ext2/3/4, Btrfs, XFS, F2FS, UDF), several partitions, name, mount, eject; buttons for GParted and GNOME Disks |
| **Protection** | LUKS2, LUKS1 and VeraCrypt volumes, recovery key, change of passphrases; BitLocker volumes can be opened |
| **Bootable drives** | Byte copy with verification (like balenaEtcher), or live drive with persistence and data partition (like UNetbootin); UEFI and BIOS |
| **Erasure** | Destruction of the keys, command of the controller, 1 to 7 passes, verification of every byte, certificate; free space only |
| **Recovery** | Image of a drive, lost partitions, deleted files with their names, recovery by content, text search, structure of files, entropy map |
| **Tests** | Real capacity (counterfeit drives), speed, camera formats and preview, microphone recording and playback, printers, scanners, telephones, serial ports, keyboards |
| **Security** | Suspicious devices, devices that changed, dangerous udev rules, history, anonymous technical report |

The interface exists in English, French, German, Dutch, Spanish, Italian, Portuguese, Indonesian, Traditional
Chinese, Japanese, Russian and Korean.

> **Encrypt rather than erase.** A USB drive keeps copies of the data in spare blocks that no program can reach. The
> [Electronic Frontier Foundation](https://ssd.eff.org) recommends encrypting a drive before its first use.

## Installation

Debian 12, Ubuntu 22.04, Linux Mint 21, Fedora, Red Hat Enterprise Linux 9 (and rebuilds), Gentoo, or later versions:

```bash
scripts/install.sh            # detects the system, installs the dependencies, builds, installs
scripts/install.sh --dry-run  # only shows what it would do
```

`/usr/local/share/usb-swiss-knife/uninstall.sh` undoes every action of the installation, including the packages that
it added. See [docs/installation.md](docs/installation.md).

## Command line

```bash
usb-swiss-knife-cli tree
usb-swiss-knife-cli format /dev/sdX --fs exfat --label BACKUP --dry-run
usb-swiss-knife-cli format /dev/sdX --fs ext4 --encrypt luks2 --recovery-key
usb-swiss-knife-cli live debian-live.iso /dev/sdX --persistence 4G
usb-swiss-knife-cli acquire /dev/sdX evidence.img
usb-swiss-knife-cli carve evidence.img recovered --type jpg,pdf
```

Every command is described in [docs/user-guide.md](docs/user-guide.md).

## Safety

- Only USB drives are accepted. A drive that the system uses is refused.
- The steps are displayed before the operation, and you type the name of the drive to confirm.
- The drive is recognized by its port, serial number, size and connection number, and verified again before each step.
- The interface never runs as root. A small helper runs one operation after the authentication by polkit.

No program can protect you from a confirmation of the wrong drive: keep a backup of important data.

## Documentation

- [User guide](docs/user-guide.md)
- [Installation](docs/installation.md)
- [Architecture](docs/architecture.md) ([PDF](docs/architecture.pdf))
- [Development](docs/development.md)
- [Reference documents about USB](docs/references/README.md): Linux kernel, USB specifications
- [Security policy](SECURITY.md), [Contributing](CONTRIBUTING.md), [Changes](CHANGELOG.md)

## License

[MIT](LICENSE), except the documents of the Linux kernel in `docs/references/linux-kernel` (GPL-2.0).

This project is not affiliated with the USB Implementers Forum. The logos of its certification program are not used.
