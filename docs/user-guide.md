# User guide

## Devices

The page shows the devices in the order of the wiring: controllers, hubs, then devices. For each one: type,
identifier (vendor:product), driver, speed and port. The search accepts a name, an identifier or a driver. The lower
part shows every detail of the selected device: interfaces, endpoints, power, drivers in use and drivers that support
it. *Test this device* opens the right page.

## Drives

![Drives](images/storage.png)

Select a drive, then:

| Button | Effect | Data |
|---|---|---|
| Format… | New partition table, one or several partitions, name, options, protection | lost |
| Erase beyond recovery… | See [Erasure](#erasure) | lost |
| Copy to an image… | Copy of every byte in a file, with SHA-256 and SHA-512 | kept |
| Test the real capacity… | Writes and reads patterns: a counterfeit drive repeats or loses them | lost |
| Measure the speed | Sequential reading, random reading, latency | kept |
| Open in the file manager | Shows the files of the volume, which is mounted first when necessary | kept |
| Format, Add, Delete a partition | One partition only | lost in this partition |
| Passphrases… | Add, change or remove a passphrase of a LUKS volume | kept |
| Overwrite the free space… | Deleted files become unrecoverable | files kept |

Each operation first shows its steps. Type the name of the drive, such as `/dev/sdb`, to start it.

### Which file system?

| Use | Choice |
|---|---|
| Exchange with Windows and macOS | exFAT |
| Television, car radio, old device | FAT32 with an MBR table (4 GB for each file) |
| Windows only | NTFS |
| Linux only | ext4, or F2FS for flash memory |
| Private data, Linux only | ext4 with LUKS2 |
| Private data, several systems | exFAT with VeraCrypt |

### Protection

- **LUKS2** is the standard of Linux. The recovery key is displayed once: print it or write it down.
- **VeraCrypt** also opens on Windows and macOS with the program VeraCrypt.
- **BitLocker** volumes can be opened. Only Windows creates them.

Nobody can recover the data of an encrypted drive without a passphrase or a recovery key.

## Bootable drive

1. Select an ISO or an image, even compressed. Paste the SHA-256 published by the author to verify the download.
2. Choose the method. *Byte copy* is the most reliable. *Live drive* keeps your files and settings between two starts, and can
   use the rest of the drive for your files.
3. Select the drive.

Persistence works with systems based on Debian Live and Ubuntu. Its partition can be encrypted (Debian Live and Kali).

## Erasure

![Erasure](images/erase.png)

Encryption before the first use protects better than an erasure, because flash memory keeps copies that no program can
reach. To erase a drive anyway:

| Situation | Profile |
|---|---|
| Before giving or selling a drive | Clear |
| Before encrypting a used drive | Random data |
| Sensitive data on flash memory | Maximum, with the erasure by the drive itself |
| Regulation | DoD or VSITR |
| Very sensitive data | Physical destruction |

The report says if the drive accepted to erase itself, if every byte was verified, and contains the certificate.

## Data recovery

![Recovery](images/recovery.png)

**Stop using the drive at once**: each writing can replace a lost file. Then create an image, and work on it. Never
recover files to the same drive.

| Tab | Use it when |
|---|---|
| Partitions | The drive looks empty, or the partition table is lost |
| Deleted files | Files were deleted: names and folders are recovered |
| Recovery by content | The drive was formatted, or the previous tab found nothing |
| Text search | You remember a word, or you search for addresses, IBAN… |
| Structure | You examine one file: dates, camera, GPS position, author |
| Data map | You verify an erasure, or search for an encrypted area |

A recovered file can be incomplete when it was stored in several fragments. Only examine the drives that belong to you, or for which you
have an authorization.

## Cameras and sound

![Cameras](images/camera.png)

The page lists the formats, resolutions and rates of the camera. *Start the preview* shows the image, and the
settings act at once. The microphone of the camera is selected automatically: record, look at the curve, then play the
recording. The page *Sound* does the same for every sound card and tests each side of the loudspeakers.

## Other devices

- **Printers, scanners**: test page through CUPS, scan with the options of the device through SANE.
- **Telephones**: model, version, battery, encryption and screenshot. Android needs “USB debugging”; Apple needs
  “Trust this computer”.
- **Serial, input**: terminal for adapters and boards, test of the keys and of the mouse buttons.

## Security

The findings explain what is unusual and what to do. *Connections* is the history of the devices, which stays on your
computer and can be disabled in the settings. *Create a technical report* replaces serial numbers and names by
aliases, so the file can be sent to someone.

## Settings

Theme, language, file manager and history of the devices. The *file manager* is the one of the desktop by default. The list
contains the known file managers that are installed, and *Other program…* accepts any program.

## About

The button *About*, at the bottom of the menu, shows the version, the address of the source code and the license.

## Command line

`usb-swiss-knife-cli --help` lists every command and option. `--dry-run` shows the steps, `--json` prints JSON, and
`--yes` skips the confirmation.

| Command | Purpose |
|---|---|
| `tree`, `list`, `show PORT` | Devices |
| `drives`, `filesystems`, `inspect IMAGE` | Drives, file systems, images |
| `format`, `layout`, `add-partition`, `format-partition`, `delete-partition` | Preparation |
| `write IMAGE DRIVE`, `live ISO DRIVE` | Bootable drives |
| `unlock`, `passphrase` | Encrypted volumes |
| `erase`, `wipe-free` | Erasure |
| `capacity`, `benchmark` | Tests |
| `acquire`, `compare`, `volumes`, `deleted`, `carve`, `search`, `analyze`, `map` | Forensics |
| `cameras`, `audio`, `audit`, `doctor`, `report` | Other devices, security, diagnosis |

Several partitions, the second one encrypted:

```bash
usb-swiss-knife-cli layout /dev/sdX --part 8G,exfat,PUBLIC --part rest,ext4,PRIVATE,luks2
```

The exit code is 0 for a success, 1 for a failure and 2 for an incorrect command.
