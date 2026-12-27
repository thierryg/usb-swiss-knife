# Reference documents about USB

| Directory | Content | License | In the repository |
|---|---|---|---|
| `linux-kernel/` | Documentation of the Linux kernel about USB, version in `linux-kernel/VERSION` | GPL-2.0, some files also BSD-2-Clause (`linux-kernel/LICENSES`) | yes |
| `usb-if/` | Specifications of the USB Implementers Forum | Copyright of their authors, not free to publish again | **no**, download them |

The MIT license of USB Swiss Knife does not apply to these documents.

## Specifications

```bash
make usb-specs   # 52 documents, 440 MB, in docs/references/usb-if
```

They are free to download from the [document library of the USB-IF](https://www.usb.org/documents), but not to publish.
The HID Usage Tables say, for example: “This specification may not be republished externally or otherwise to the public.”
Git therefore ignores the directory `usb-if`.

| Directory | Content |
|---|---|
| `base` | USB 2.0, USB 3.2, USB4 2.0, eUSB2, inter-chip, On-The-Go |
| `connectors-and-power` | Type-C, UCSI, Power Delivery, older connectors |
| `class-common` | Common class, billboard, firmware update (DFU), debug, test and measurement, I3C |
| `class-mass-storage` | Overview, bulk-only, CBI, UFI, UASP |
| `class-hid` | HID, usage tables, force feedback, power devices, point of sale, monitors |
| `class-audio-video` | Audio 1.0, 2.0 and 4.0, MIDI, video (UVC) 1.5 |
| `class-communication` | CDC and its subclasses, NCM, EEM |
| `class-printer-smart-card` | Printers, IPP over USB, smart cards (CCID, ICCD) |

Compliance test specifications and test tools are not included.

The interfaces of the host controllers belong to Intel, which refuses automatic downloads. Open them in a browser:
[xHCI](https://www.intel.com/content/dam/www/public/us/en/documents/technical-specifications/extensible-host-controler-interface-usb-xhci.pdf),
[EHCI](https://www.intel.com/content/dam/www/public/us/en/documents/technical-specifications/ehci-specification-for-usb.pdf).

USB is not an IETF standard: no title in the [RFC index](https://www.rfc-editor.org/rfc-index.txt) mentions it (December 2026).

## Linux kernel

| Start here | Subject |
|---|---|
| `linux-kernel/Documentation/usb/` | Class drivers, gadgets, authorization, usbmon, USB/IP |
| `linux-kernel/Documentation/driver-api/usb/` | API for drivers, power management, Type-C |
| `linux-kernel/Documentation/ABI/` | Files of sysfs, which this program reads |
| `linux-kernel/Documentation/hid/` | Keyboards, mice and other HID devices |
| `linux-kernel/Documentation/devicetree/bindings/` | Description of the controllers of embedded boards |

`tools/docs/fetch_usb_docs.py kernel v7.4` replaces this directory by the documents of another version. Translations and
lists of television cards are left out. Some links lead to files of the kernel that are not copied here.
