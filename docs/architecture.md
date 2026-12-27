---
title: USB Swiss Knife
subtitle: Architecture document, version 1.0.0
---

# Purpose and scope

USB Swiss Knife is a toolbox for the USB devices of a Linux computer. It shows the complete
tree of the devices with their drivers, prepares and protects storage devices, recovers lost data, and tests
cameras, sound cards, printers, scanners, telephones, serial adapters and input devices.

This document describes the structure of the program, the reasons for the main decisions, the
security model and the tests. It is written for developers and for people who review the security of
the program.

| Function | Main classes | Privilege |
|---|---|---|
| Tree of the devices, drivers, descriptors | `SysfsUsbInventory`, `DriverResolver`, `DescriptorParser` | none |
| Formatting, partitions, encryption | `StorageRequest`, `buildPlan`, `PlanExecutor` | helper |
| Bootable and live drives | `ImageInspector`, `IsoExtractor`, `BootConfigPatcher` | helper |
| Erasure with verification | `FillStep`, `HardwareEraseStep`, `CertificateStep` | helper |
| Acquisition, capacity and speed | `BlockIo` | helper |
| Recovery and analysis of images | `ForensicEngine`, `FormatRegistry` | none |
| Cameras and sound | `V4l2Camera`, `AudioInventory` | none |
| Printers, scanners, telephones, serial | `PrinterManager`, `ScannerManager`, `AndroidBridge`, `AppleBridge`, `SerialPort` | none |
| Audit, history, support report | `auditDevices`, `DeviceHistory`, `createSupportBundle` | none |

## Constraints

- An operation must never reach the wrong drive, even when the user disconnects and reconnects devices.
- The graphical interface never runs as root.
- A passphrase never appears in an argument list, in an environment variable, in a log or on a disk.
- The program works on Debian, Ubuntu, Linux Mint, Fedora, Red Hat Enterprise Linux and Gentoo.
- The oldest supported tools are GCC 12, CMake 3.22 and Qt 6.2, the versions of Ubuntu 22.04.

# Overview

## Components

The program consists of three executables that share one static library. Only the helper runs as
root, and only for the duration of one operation.

```mermaid
flowchart TB
    subgraph session["Session of the user"]
        gui["usb-swiss-knife<br/>graphical interface (Qt Widgets)"]
        cli["usb-swiss-knife-cli<br/>command line, JSON output"]
    end
    subgraph root["Root, one process for each operation"]
        helper["usb-swiss-knife-helper"]
    end
    core["usk_core<br/>static library"]
    polkit["polkit<br/>authentication"]
    udisks["UDisks2<br/>mount, unlock, eject"]
    programs["System programs<br/>mkfs, sfdisk, cryptsetup, grub, fls, adb…"]
    kernel["Kernel<br/>sysfs, block devices, V4L2, ALSA, tty"]
    gui --> core
    cli --> core
    helper --> core
    gui -- "pkexec" --> polkit
    cli -- "pkexec" --> polkit
    polkit --> helper
    core -- "D-Bus" --> udisks
    core --> programs
    core --> kernel
```

## Layers

The dependencies go in one direction. The domain knows neither the interface nor the operating system: it
reaches them through abstract classes (ports), and each port has an implementation for Linux and a fake for the
tests.

```mermaid
flowchart TB
    subgraph presentation["Presentation"]
        pages["Pages and dialogs"]
        commands["Commands"]
    end
    subgraph application["Application"]
        model["AppModel"]
        client["HelperClient"]
        executor["PlanExecutor"]
    end
    subgraph domain["Domain"]
        request["StorageRequest"]
        plan["buildPlan"]
        guard["SafetyGuard"]
        parsers["Parsers and audits"]
    end
    subgraph ports["Ports"]
        iusb["IUsbInventory"]
        iblock["IBlockInventory"]
        irunner["IProcessRunner"]
        isystem["ISystemPort"]
        icamera["ICameraProvider"]
        ibytes["IByteSource"]
    end
    subgraph adapters["Adapters for Linux"]
        linux["SysfsUsbInventory, LsblkInventory,<br/>SystemProcessRunner, LinuxSystemPort,<br/>V4l2Provider, FileSource"]
    end
    presentation --> application --> domain
    application --> ports
    domain --> ports
    linux -. "implements" .-> ports
```

## Source tree

| Directory | Content |
|---|---|
| `src/core/common` | `Result`, `Message`, `Secret`, processes, files, units |
| `src/core/usb` | Inventory, descriptors, drivers, classification, diagnostics, monitoring |
| `src/core/storage` | Drives, requests, plans, execution, images, boot, VeraCrypt format |
| `src/core/devices` | Inspectors, telephones, printers, scanners, serial ports, HID |
| `src/core/media` | Cameras (V4L2) and sound (ALSA) |
| `src/core/forensics` | Byte sources, format parsers, carving, search, entropy |
| `src/core/security` | Audit, history of the devices, support report |
| `src/helper` | The privileged program |
| `src/cli`, `src/gui`, `src/app` | Command line, interface, start of the interface |
| `tests` | Unit, interface, script, container and virtual machine tests |

## Main decisions

| Decision | Reason | Consequence |
|---|---|---|
| C++23 | `std::expected` makes each failure visible in the type of the function | GCC 12 or later |
| One-shot helper instead of a service | Nothing runs as root between two operations | One authentication for each operation |
| Typed requests, never commands | A compromised interface cannot run an arbitrary program as root | Each operation is written in the helper |
| Plan computed by a pure function | The preview and the execution use the same code | The plan can be tested without a drive |
| System programs for `mkfs` and LUKS | They are maintained, audited, and known by administrators | Dependencies, checked before the first change |
| VeraCrypt written in the program | No distribution provides a command-line tool that creates volumes | Compatibility verified with `cryptsetup` |
| sysfs instead of libusb | No request is sent to a device, and no privilege is needed | Only what the kernel publishes is visible |
| Forensics on images only | The evidence is never modified, and no privilege is needed | The drive is first copied to a file |

# Domain model

## USB devices

```mermaid
classDiagram
    class IUsbInventory {
        <<interface>>
        +devices() QList~UsbDevice~
    }
    class SysfsUsbInventory {
        -readDevice(id) UsbDevice
        -readInterface(path) UsbInterface
    }
    class DriverResolver {
        +modulesFor(modalias) QStringList
    }
    class UsbIds {
        +vendor(id) QString
        +product(vendor, product) QString
    }
    class UsbDevice {
        +id
        +vendorId, productId
        +serial
        +speedMbps
        +kind
        +parentId()
        +drivers()
    }
    class UsbInterface {
        +classCode, subclassCode, protocolCode
        +driver
        +supportedDrivers
    }
    class DeviceClassifier {
        +classify(device)$
    }
    class UsbMonitor {
        +changed()
    }
    IUsbInventory <|.. SysfsUsbInventory
    SysfsUsbInventory *-- DriverResolver
    SysfsUsbInventory *-- UsbIds
    SysfsUsbInventory ..> DeviceClassifier
    SysfsUsbInventory ..> UsbDevice : creates
    UsbDevice "1" *-- "many" UsbInterface
    UsbMonitor ..> IUsbInventory : new reading
```

The identifier of a device is its physical position: `3-2.1` is the first port of the hub connected to the second
port of bus 3. The parent is deduced from it, which gives the tree without another source.

`DriverResolver` reads `modules.alias` and `modules.builtin.modinfo` of the running kernel. The program can
therefore show the driver in use, and also the drivers that support the device when none is loaded.

`DeviceClassifier` finds the main function of a device from the classes of its interfaces, then from its driver
and its vendor. A camera with a microphone stays a camera, and the microphone is listed in its functions.

## Drives and requests

```mermaid
classDiagram
    class Drive {
        +disk Volume
        +identity DeviceIdentity
        +partitionTable
        +allVolumes()
    }
    class Volume {
        +children List~Volume~
        +path
        +size, start, number
        +filesystem, label
        +mountPoints
    }
    class DeviceIdentity {
        +node
        +usbId
        +vendorProduct
        +serial
        +size
        +diskSequence
    }
    class StorageRequest {
        +device
        +operation
        +validate() Status
        +isDestructive() bool
        +toJson() / fromJson()
    }
    class StorageOperation {
        <<variant>>
        LayoutRequest
        FormatPartitionRequest
        AddPartitionRequest
        DeletePartitionRequest
        EraseRequest
        WipeFreeSpaceRequest
        WriteImageRequest
        LiveUsbRequest
        AcquireRequest
        CapacityTestRequest
        BenchmarkRequest
        LuksKeyRequest
        UnlockRequest
    }
    class FilesystemCatalog {
        +find(id)$
        +validate(...)$ Status
        +formatCommand(...)$ ProcessRequest
    }
    Drive *-- Volume
    Drive *-- DeviceIdentity
    StorageRequest *-- DeviceIdentity
    StorageRequest *-- StorageOperation
    StorageRequest ..> FilesystemCatalog
```

A node such as `/dev/sdb` does not identify a drive, because the kernel gives the name to the next drive that is
connected. `DeviceIdentity` adds the port, the identifiers, the serial number, the size, and the sequence number that
the kernel gives to each connection (Linux 5.15 and later).

`FilesystemCatalog` describes ten file systems and their options as data. The interface builds its form from this
description, the command line prints it, and the helper validates the values with it. An option that is not in the
catalog, or a value that does not follow its type, is refused.

# Storage engine

## Plan and execution

```mermaid
classDiagram
    class buildPlan {
        <<function>>
        StorageRequest, Drive → Result~Plan~
    }
    class Plan {
        +steps
        +mappings
    }
    class Step {
        +title Message
        +action StepAction
        +weight
        +commandLine()
    }
    class StepAction {
        <<variant>>
        ReleaseStep, CommandStep, WaitForNodesStep
        FillStep, HardwareEraseStep, CertificateStep
        ChecksumStep, CheckFilesStep, WriteImageStep
        ExtractIsoStep, PrepareRootStep, VeraCryptStep
        AcquireStep, CapacityTestStep, BenchmarkStep
        WipeFreeSpaceStep, KeepOneKeyStep, FlushStep
    }
    buildPlan ..> Plan : returns
    Plan *-- Step
    Step *-- StepAction
```

The executor receives the plan, and reaches the computer through ports only.

```mermaid
classDiagram
    direction LR
    class PlanExecutor {
        +execute(request) Result~QJsonObject~
        -verifyDrive()
        -run(step) Status
    }
    class IOperationObserver {
        <<interface>>
        +planReady()
        +stepStarted()
        +progress()
        +message()
        +isCancelled()
    }
    class ISystemPort {
        <<interface>>
        +lockDrive()
        +unmount()
        +mountVolume()
        +openAsUser()
        +createKeyFile()
    }
    class SafetyGuard {
        +blockers(drive)$
        +locate(drives, identity, destructive)$
    }
    PlanExecutor ..> buildPlan
    PlanExecutor ..> SafetyGuard
    PlanExecutor --> IOperationObserver
    PlanExecutor --> ISystemPort
    PlanExecutor --> IBlockInventory
    PlanExecutor --> IProcessRunner
    ISystemPort <|.. LinuxSystemPort
```

`buildPlan` reads nothing and changes nothing. The interface calls it to show the steps before the confirmation, and
the helper calls it again to execute them. The helper does not receive the plan: it receives the request.

## Sequence of an operation

```mermaid
sequenceDiagram
    actor User
    participant GUI as OperationDialog
    participant Client as HelperClient
    participant Polkit
    participant Helper as PlanExecutor (root)
    participant Drive
    User->>GUI: chooses the operation
    GUI->>GUI: SafetyGuard, buildPlan
    GUI-->>User: drive, steps, missing programs
    User->>GUI: types /dev/sdb, then Start
    GUI->>Client: start(request)
    Client->>Polkit: pkexec helper
    Polkit-->>User: password
    Polkit->>Helper: starts as root
    Client->>Helper: request (one JSON line)
    Helper->>Helper: validate, read the drives, SafetyGuard
    Helper->>Helper: buildPlan, required programs
    Helper->>Drive: lock
    Helper-->>Client: plan
    loop each step
        Helper->>Drive: read the identity again
        Helper->>Drive: action
        Helper-->>Client: step, progress, message
    end
    Helper->>Drive: close the volumes, unlock
    Helper-->>Client: finished (result or error)
    GUI-->>User: result and report
```

The same drive is verified before the first change and again before each step that changes the drive. Volumes and
encrypted mappings are closed by guards (`RAII`), after a success, a failure or a cancellation. After a destructive
operation, the helper also waits until udev has published the partitions again, so another operation can start at once.

## Cancellation and interruption

A user cannot send a signal to a process of root. The standard input of the helper therefore stays open during the
operation, and closing it is the order to stop. The same mechanism covers a crash of the interface.

```mermaid
stateDiagram-v2
    [*] --> Preview
    Preview --> Refused : safety rule or missing program
    Preview --> Authentication : confirmed
    Authentication --> Preview : refused
    Authentication --> Running : accepted
    Running --> Stopping : cancel, or end of the interface
    Stopping --> Cleaning
    Running --> Cleaning : success or failure
    Cleaning --> Finished : volumes closed, drive unlocked
    Refused --> [*]
    Finished --> [*]
```

A cancelled format or copy leaves a drive without usable content. The interface says that the operation did not
finish. It never announces a success that was not verified.

## Bootable drives

`ImageInspector` reads the image without privilege and finds what it is: hybrid ISO, disk image, Debian, Ubuntu,
Fedora, Arch or Windows system, support of UEFI and of persistence.

| Method | Use | Result |
|---|---|---|
| Byte copy | Any hybrid ISO or disk image, even compressed (gz, xz, zst, bz2) | Identical to the image, read again and compared |
| Live drive | Debian, Ubuntu and similar systems, installation of Windows | Files on FAT32, optional persistence and data partition |

```mermaid
flowchart TB
    iso["ISO"] --> sum["Verify the SHA-256<br/>(optional)"]
    sum --> fit["Verify that the files fit"]
    fit --> release["Release and lock the drive"]
    release --> table["New partition table"]
    table --> boot["FAT32: files of the system"]
    table --> persistent["ext4: persistence<br/>optional LUKS"]
    table --> data["exFAT: files of the user<br/>(optional)"]
    boot --> patch["Boot menus:<br/>persistence, new label"]
    patch --> grub["GRUB for BIOS<br/>(warning when absent)"]
    persistent --> conf["persistence.conf<br/>or casper-rw"]
```

FAT32 limits a file to 4 GB. The image `install.wim` of Windows is split by `wimlib-imagex`. Any other file above
the limit stops the operation before the first change.

## Encryption

| Type | Creation | Opening | Compatible with |
|---|---|---|---|
| LUKS2 (default, Argon2id) | yes | yes | Linux |
| LUKS1 (PBKDF2) | yes | yes | older Linux systems |
| VeraCrypt (AES-XTS, SHA-512) | yes | yes | Linux, Windows, macOS |
| BitLocker | no | yes | Windows |

No program for Linux creates BitLocker volumes, so the program refuses and suggests VeraCrypt. An optional recovery
key of about 194 bits can be added to LUKS volumes. It is displayed once.

## Erasure

The [Electronic Frontier Foundation](https://ssd.eff.org) explains that the erasure of flash memory is not reliable,
because the controller keeps copies in spare blocks that no program can reach. The program says so in the dialog, and
recommends encrypting a drive before its first use. When an erasure is needed, it does everything that software can
do, in this order:

1. destroy the key slots of every LUKS volume: the encrypted data becomes unreadable at once, copies included;
2. remove the signatures;
3. optionally, ask the controller to erase itself (`SANITIZE` commands, then discard with zeros);
4. overwrite the whole drive with the selected passes;
5. read the drive and compare every byte;
6. create a certificate with the identity of the drive, the passes and the result.

| Profile | Passes | Use |
|---|---|---|
| Clear | zeros | NIST SP 800-88 Clear: enough before giving a drive |
| Random | random | Also hides which areas were used |
| Maximum | random, random, zeros | Flash memory: replaces most of the spare blocks |
| DoD 5220.22-M | zeros, ones, random | Only for a regulation |
| VSITR | 7 passes | Only for a regulation |

The 35 passes of Gutmann are not offered: they target encodings of disks of the 1990s and only wear flash memory. ATA
Secure Erase is not offered either: USB bridges transmit it badly, and an interruption can lock a drive.

# Forensics

```mermaid
classDiagram
    class IByteSource {
        <<interface>>
        +size()
        +read(offset, length)
    }
    class IFormatParser {
        <<interface>>
        +magic()
        +parse(source, offset, limit) ParsedFile
    }
    class FormatRegistry {
        +parse(source, offset)
        +extensions()
    }
    class Field {
        +name, value
        +offset, size
        +children
    }
    class ForensicEngine {
        <<functions>>
        findVolumes()
        carveFiles()
        searchText()
        mapContent()
    }
    class DeletedFileFinder {
        +list(image, volume)
        +recover(image, file, directory)
    }
    IByteSource <|.. MemorySource
    IByteSource <|.. FileSource
    FormatRegistry o-- IFormatParser
    IFormatParser ..> Field : tree
    ForensicEngine ..> FormatRegistry
    ForensicEngine ..> IByteSource
    DeletedFileFinder ..> IProcessRunner : fls, icat
```

| Tool | Method | Inspired by |
|---|---|---|
| Partitions | MBR and GPT tables, then headers of file systems at the usual positions | TestDisk |
| Deleted files | Entries that the file system still contains, with their names | The Sleuth Kit |
| Recovery by content | Header, then size computed by the parser of the format | PhotoRec, Foremost |
| Text search | UTF-8 and UTF-16 in the whole image, free space included, with presets | bulk_extractor |
| Structure | Field-by-field decoding with positions, EXIF and GPS metadata | Hachoir |
| Data map | Entropy of each block: empty, readable, or random | binwalk |

A parser works on hostile or damaged data. It never trusts a length, each loop is limited, and a reading after the end
returns zeros instead of an error. The names of recovered files come from the evidence too: components such as `..`
are replaced, and an existing file is never overwritten.

```mermaid
sequenceDiagram
    participant Page as ForensicsPage
    participant Carver as carveFiles
    participant Registry as FormatRegistry
    participant Source as FileSource
    Page->>Carver: image, options (worker thread)
    loop blocks of 4 MB
        Carver->>Source: read
        Carver->>Carver: search the constant bytes, aligned on a sector
        Carver->>Registry: parse(offset)
        Registry-->>Carver: format, exact size, complete or not
        Carver->>Carver: write, SHA-256, duplicates
        Carver-->>Page: found file
    end
    Carver-->>Page: list
```

Known limit: a file that is stored in several fragments is recovered up to the end of its first fragment.

# Devices other than drives

`InspectorRegistry` holds one strategy for each kind of device. A new kind needs one class and one line in
`createDefault()`.

```mermaid
classDiagram
    class InspectorRegistry {
        +add(inspector)
        +inspect(device) DeviceReport
    }
    class IDeviceInspector {
        <<interface>>
        +supports(device) bool
        +inspect(device) DeviceReport
    }
    class ICameraProvider {
        <<interface>>
        +cameras()
        +open(node) ICamera
    }
    class ICamera {
        <<interface>>
        +controls()
        +start(format, size, rate)
        +frame() QImage
    }
    InspectorRegistry o-- IDeviceInspector
    ICameraProvider <|.. V4l2Provider
    ICamera <|.. V4l2Camera
    V4l2Provider ..> V4l2Camera
    CameraPage --> ICameraProvider
    CameraPage --> RecorderPanel : microphone of the camera
    AudioPage --> RecorderPanel
    RecorderPanel ..> AudioInventory
```

| Device | Test | Access |
|---|---|---|
| Camera | Formats, resolutions, rates, live preview, controls, picture | V4L2, memory-mapped buffers |
| Microphone | Recording, level, curve, playback, diagnosis of silence and distortion | `arecord`, `aplay` |
| Loudspeakers | Tone on each side | `aplay` |
| Printer | Test page | CUPS (`lp`, `lpstat`) |
| Scanner | Options of the device, scan, save | SANE (`scanimage`) |
| Android | Model, version, battery, encryption, screenshot, installation | `adb` |
| Apple | Model, version, battery, pairing, screenshot | libimobiledevice |
| Serial adapter | Terminal with text and hexadecimal display | termios |
| Keyboard, mouse | Keys, buttons and wheel | Qt events |

The camera stops as soon as its page is hidden, so its light always tells the truth.

# User interface

```mermaid
classDiagram
    class AppModel {
        +devices()
        +drives()
        +findings()
        +refresh()
        +changed()
    }
    class Services {
        +runner, usb, blocks
        +cameras, audio
        +historyFile
    }
    class MainWindow {
        +showPage(id)
    }
    class OperationDialog {
        +succeeded()
    }
    MainWindow *-- "11" Page
    Page --> AppModel : observes
    AppModel --> Services
    UsbMonitor --> AppModel : refresh
    StoragePage ..> OperationDialog
    BootPage ..> OperationDialog
    OperationDialog --> HelperClient
```

- No page modifies a drive. Each destructive action creates a `StorageRequest` and gives it to `OperationDialog`,
  the only class that starts the helper.
- Everything slow runs in `runAsync`, which calls back in the thread of the interface, and only if the page still
  exists.
- `AppModel` is the single source of the state. A refresh that is requested during another one runs after it.
- The colors, light and dark, are in `Theme`. The pages work from 480 pixels of width.

![Devices](images/devices.png)

![Drives](images/storage.png)

![Confirmation of an erasure](images/confirmation.png)

## Languages

The interface exists in English, French, German, Dutch, Spanish, Italian, Portuguese, Indonesian, Traditional Chinese,
Japanese, Russian and Korean. The core never produces a translated sentence: it returns a `Message`, a template with
its arguments. The helper, which has no language, sends the template, and the interface translates it. The logs and the
JSON output stay in English.

# Security

## Trust boundaries

```mermaid
flowchart LR
    device["USB device<br/>(hostile)"] --> gui
    file["Images and files<br/>(hostile)"] --> gui
    gui["Interface<br/>rights of the user"] -- "typed request" --> boundary{{"polkit"}}
    boundary --> helper["Helper<br/>root"]
    helper --> drive["Selected drive only"]
```

| Threat | Protection |
|---|---|
| The name `/dev/sdb` now belongs to another drive | Complete identity, verified before each change |
| Operation on the disk of the system | USB drives only, no system mount point, swap, LVM or RAID in the whole tree of volumes |
| The interface is compromised | Typed requests, validated again by the helper; no command, no option, no path of a program |
| Use of the helper to read or replace a file of root | Files are opened by a child process with the identity of the user |
| Passphrase visible in `/proc`, a log or a memory dump | Pipes and files in memory, `Secret` wiped after use, no core dump |
| Modified environment | Fixed `PATH`, dangerous variables removed, `umask 077` |
| Another program mounts the drive during the operation | Exclusive lock (`flock`), respected by udev |
| Label or name of a device that contains commands | No shell: programs receive a list of arguments |
| Malformed descriptors, images or files | Limits on each length and each loop, tests with damaged data |
| Links in an ISO that lead to files of the computer | Links that leave the image are ignored |
| Private data in a report | Serial numbers, names of volumes, of the user and of the computer are replaced by aliases |

polkit asks for the password of an administrator for each operation (`auth_admin`). The answer is not kept, because
the next operation can destroy another drive.

## Audit of the devices

`auditDevices` searches the signs of an attack device: a storage device or a network adapter that is also a keyboard, a keyboard with a serial
port, an invalid vendor, two devices with the same identity, or a device whose functions changed since its first
connection. `auditUdevRules` reports the rules that give every user access to a device. These findings are
indications: a legitimate product can have the same functions.

The program observes. It does not block devices: this is the role of [USBGuard](https://usbguard.github.io).

# Protocol of the helper

One JSON object for each line, in UTF-8. The request is the first line of the standard input, limited to 1 MB.

```json
{"device": {"node": "/dev/sdb", "usbId": "3-2.1", "serial": "…", "size": 32000000000},
 "operation": "erase", "profile": "clear", "verify": true, "hardware": false}
```

| Event | Content |
|---|---|
| `plan` | Titles of the steps |
| `step` | Index of the step that starts |
| `progress` | Fraction of the whole operation, speed |
| `message` | Information or warning to display |
| `finished` | `success`, then `data`, or `code`, `error` and `details` |

The exit code 126 of `pkexec` means that the authentication was refused.

# Error handling

Each function that can fail returns `Result<T>`, an alias of `std::expected<T, Error>`. An `Error` has a family
(`ErrorCode`), a translatable message for the user, and technical details such as the output of a program. The
compiler warns when a result is ignored (`[[nodiscard]]`). Exceptions are not used for expected failures.

# Design patterns

| Pattern | Where | Reason |
|---|---|---|
| Ports and adapters | `IUsbInventory`, `ISystemPort`, `IProcessRunner`… | Tests without hardware |
| Command | `StorageRequest` | One serializable object for each operation |
| Builder | `buildPlan` | Ordered steps from a request |
| Visitor | `StepAction`, `StorageOperation` (`std::variant`) | The compiler verifies that each case is handled |
| Template method | `PlanExecutor::execute` | Same verifications and cleaning for each operation |
| Strategy | `IDeviceInspector`, `IFormatParser` | New devices and formats without modification |
| Registry | `InspectorRegistry`, `FormatRegistry`, `FilesystemCatalog` | One place to add an element |
| Composite | `Field`, `Volume` | Trees of fields and of volumes |
| Observer | `AppModel`, `UsbMonitor`, `IOperationObserver` | Updates without coupling |
| Proxy | `HelperClient` | Local object for a remote process |
| Adapter | `DeletedFileFinder`, `AndroidBridge` | Uniform access to external programs |
| RAII | `Guard`, `Mount`, `FileDescriptor`, `Secret` | Cleaning in every case |

# Tests

| Level | What it verifies | Needs |
|---|---|---|
| Unit (GoogleTest, GoogleMock) | Parsers, plans, safety rules, execution with fakes, byte-level functions on files | nothing |
| Interface | Pages and dialogs with a simulated computer and a fake helper | nothing (offscreen) |
| Command line and scripts | Real commands on files, installer with a simulated `sudo` | nothing |
| Containers | Complete installation, use and removal; same packages afterwards | Docker |
| Virtual machine | Real operations on simulated USB drives, with the real tools and kernel | KVM |

The destructive operations are only executed in the virtual machine. The script refuses to run anywhere else. It
formats the ten file systems, opens the encrypted volumes with `cryptsetup`, recovers files, compares images, erases
drives and reads them, replaces a drive during an operation, and creates a Debian live drive. That drive was then
started in BIOS and in UEFI mode, where the persistence kept a file after a restart.

# Known limits

- BitLocker volumes can be opened, not created.
- The capacity test destroys the content of the drive.
- A quick capacity test samples the drive. Only the complete test is a proof.
- Persistence is available for systems based on Debian Live and on Ubuntu (casper).
- The names of the fields of a decoded file are not translated: they are the terms of the specifications.
