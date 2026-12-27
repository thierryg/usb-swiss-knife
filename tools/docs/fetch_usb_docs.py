#!/usr/bin/env python3
"""Collects the reference documents about USB in docs/references.

    tools/docs/fetch_usb_docs.py specs          downloads the specifications of the USB-IF
    tools/docs/fetch_usb_docs.py kernel [TAG]   updates the documents of the Linux kernel

The specifications are free to download, but their license forbids publishing them again. They
are stored in docs/references/usb-if, which Git ignores: never commit this directory.
The documents of the kernel are under the GPL-2.0 and belong to the repository.
"""

import argparse
import concurrent.futures
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.error
import urllib.parse
import urllib.request
import zipfile

REFERENCES = pathlib.Path(__file__).resolve().parent.parent.parent / "docs" / "references"
LIBRARY = "https://www.usb.org/sites/default/files/"
KERNEL = "https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git"
KERNEL_TAG = "v7.4"

# Directory, then names of the files in the document library of the USB-IF (December 2026).
SPECIFICATIONS = {
    "base": [
        "usb_20_20250603.zip",
        "usb_32_202206_1.zip",
        "USB4 Specification November 2025.zip",
        "eUSB2_0_20240927.zip",
        "Embedded USB2 Version 2.0 Supplement to the USB 2.0 Specification_0.pdf",
        "documents/superspeed_inter-chip_supplement_1_02_19may2014.pdf",
        "documents/usb_otg_and_eh_3-0_release_1_1_10may2012.pdf",
        "USB_OTG_v2.0_Amendment_final_052609.pdf",
    ],
    "connectors-and-power": [
        "USB Type-C 2.5 Release 202603.zip",
        "USB Type-C Connector System Software Interface Revision_3.2 OR.zip",
        "USB Type-C Locking Connector Specification.zip",
        "USB_Type-C_Bridge_Spec110117.zip",
        "USB_PD_R3.3_V1.0.zip",
        "USB 3.1 Legacy Cable and Connector Revision 1.0.zip",
        "CabConn20.pdf",
    ],
    "class-common": [
        "usbccs10.pdf",
        "USB Billboard Rev 1.2.2 20210209.zip",
        "DFU_1.1.pdf",
        "documents/usb_debug_class_rev_1_0_final_0.pdf",
        "ContentSecurity_v2.0.pdf",
        "USB I3C Device Class Revision 1.1.pdf",
        "USBTMC_1_006a.zip",
        "usbir10.pdf",
    ],
    "class-mass-storage": [
        "Mass_Storage_Specification_Overview_v1.4_2-19-2010.pdf",
        "usbmassbulk_10.pdf",
        "usb_msc_cbi_1.1.pdf",
        "usbmass-ufi10.pdf",
        "uasp_1_0.zip",
        "UASP_Bootability_Rev_1_0.zip",
    ],
    "class-hid": ["hid1_11.pdf", "hut1_7.pdf", "pid1_01_0.pdf", "pdcv11.pdf", "pos1_02.pdf", "usbmon10.pdf"],
    "class-audio-video": [
        "audio10.pdf",
        "frmts10.pdf",
        "termt10.pdf",
        "Audio2_with_Errata_and_ECN_through_Sep_14_2026.pdf",
        "USB Audio v4.0_1.zip",
        "midi10.pdf",
        "USB MIDI v2_0.pdf",
        "USB_Video_Class_1_5.zip",
        "USB_AV_Specification_Rev_1.0.zip",
        "AV_BDP_v1.0.pdf",
    ],
    "class-communication": ["CDC1.2_WMC1.1_012011_0.zip", "NCM11_20260205.zip", "CDC_EEM10.pdf"],
    "class-printer-smart-card": [
        "usbprint11a021811.pdf",
        "IPP_0.zip",
        "DWG_Smart-Card_CCID_Rev110.pdf",
        "DWG_Smart-Card_USB-ICC_ICCD_rev10.pdf",
    ],
}

# Everything about USB in the documentation of the kernel, except the translations and the lists of cards.
KERNEL_DIRECTORIES = ("usb/", "driver-api/usb/", "devicetree/bindings/usb/", "hid/")
KERNEL_NAMES = re.compile(r"(^|[/_.,-])(usb|typec|uvc|cdc_mbim|xhci|ehci|ohci|dwc3|musb|thunderbolt)", re.IGNORECASE)
KERNEL_EXCLUDED = re.compile(r"^translations/|cardlist")
KERNEL_LICENSES = ("COPYING", "LICENSES/preferred/GPL-2.0", "LICENSES/preferred/BSD-2-Clause",
                   "LICENSES/exceptions/Linux-syscall-note")


def download(directory, name):
    """Returns the problem, or None. A complete file is never downloaded twice."""
    target = REFERENCES / "usb-if" / directory / pathlib.PurePosixPath(name).name
    if target.exists():
        return None
    target.parent.mkdir(parents=True, exist_ok=True)
    request = urllib.request.Request(LIBRARY + urllib.parse.quote(name), headers={"User-Agent": "Mozilla/5.0"})
    partial = target.with_name(target.name + ".part")
    try:
        with urllib.request.urlopen(request, timeout=60) as answer, open(partial, "wb") as output:
            shutil.copyfileobj(answer, output)
        # The site can answer with a page instead of the document.
        with open(partial, "rb") as file:
            start = file.read(1024)
        if target.suffix == ".zip" and not zipfile.is_zipfile(partial) or target.suffix == ".pdf" and b"%PDF" not in start:
            raise ValueError("the answer is not the expected document")
    except (OSError, ValueError) as error:
        partial.unlink(missing_ok=True)
        return f"{name}: {error}"
    partial.replace(target)
    if target.suffix == ".zip":
        with zipfile.ZipFile(target) as archive:  # extract() never writes outside of the directory.
            for member in archive.namelist():
                if member.lower().endswith(".pdf"):
                    archive.extract(member, target.with_suffix(""))
    return None


def fetch_specifications():
    items = [(directory, name) for directory, names in SPECIFICATIONS.items() for name in names]
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        problems = [problem for problem in pool.map(lambda item: download(*item), items) if problem]
    print(f"{len(items) - len(problems)} of {len(items)} specifications in {REFERENCES / 'usb-if'}")
    print("Their license forbids publishing them again: do not commit them.")
    if problems:
        sys.exit("Not downloaded:\n  " + "\n  ".join(problems))


def fetch_kernel(tag):
    def git(*arguments):
        return subprocess.run(["git", "-C", work, *arguments], check=True, capture_output=True, text=True).stdout

    with tempfile.TemporaryDirectory() as work:
        git("clone", "-q", "--depth", "1", "--branch", tag, "--filter=blob:none", "--no-checkout", KERNEL, ".")
        prefix = "Documentation/"
        files = [name for name in git("ls-tree", "-r", "--name-only", "HEAD", prefix).splitlines()
                 if (short := name[len(prefix):]) and not KERNEL_EXCLUDED.search(short)
                 and (short.startswith(KERNEL_DIRECTORIES) or KERNEL_NAMES.search(short))]
        files += KERNEL_LICENSES
        git("sparse-checkout", "set", "--no-cone", *("/" + name for name in files))
        git("checkout", "-q")
        commit = git("log", "-1", "--format=%H").strip()
        target = REFERENCES / "linux-kernel"
        new = pathlib.Path(work) / "selection"
        for name in files:
            (new / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(pathlib.Path(work) / name, new / name)
        (new / "VERSION").write_text(f"{tag}\n{commit}\n{KERNEL}\n", encoding="utf-8")
        if target.exists():
            if not (target / "VERSION").exists():
                sys.exit(f"{target} was not created by this script, so it was not replaced.")
            shutil.rmtree(target)
        shutil.copytree(new, target)
    print(f"{len(files)} files of Linux {tag} in {target}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("specs", help="specifications of the USB-IF, for this computer only")
    kernel = commands.add_parser("kernel", help="documents of the Linux kernel")
    kernel.add_argument("tag", nargs="?", default=KERNEL_TAG)
    options = parser.parse_args()
    if options.command == "specs":
        fetch_specifications()
    else:
        fetch_kernel(options.tag)


if __name__ == "__main__":
    main()
