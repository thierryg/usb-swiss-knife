#!/usr/bin/env python3
"""Runs the storage scenarios in disposable virtual machines, on simulated USB drives.

    vm.py --work DIR prepare                 downloads Debian and installs the packages
    vm.py --work DIR run PROGRAMS [NAME...]  runs the groups of scenarios.sh, in parallel
    vm.py --work DIR boot DISK [--bios]      starts a computer from a drive made by a scenario

PROGRAMS is the build directory that contains usb-swiss-knife-cli and its helper. The machines
have no access to the USB devices or to the disks of the computer. Their own disk is an overlay
that is deleted at the end.
"""

import argparse
import concurrent.futures
import pathlib
import re
import select
import shutil
import subprocess
import sys
import time
import urllib.request

IMAGE = "https://cloud.debian.org/images/cloud/trixie/latest/debian-13-nocloud-amd64.qcow2"
PACKAGES = """dosfstools exfatprogs ntfs-3g btrfs-progs xfsprogs f2fs-tools udftools e2fsprogs
cryptsetup-bin fdisk grub-pc-bin grub2-common sleuthkit sg3-utils udisks2 polkitd pkexec usbutils
wimtools python3 libqt6core6t64 libqt6dbus6 libqt6gui6 libarchive13t64 libssl3t64 libudev1 zstd xz-utils"""
GROUPS = ["filesystems", "encryption", "images", "erasure", "safety"]
PASSWORD = "simulation"  # Only for the disposable machines, which nothing can reach.
FIRMWARE = "/usr/share/OVMF/OVMF_CODE_4M.fd"


class Machine:
    """Debian started by QEMU and driven through its serial console."""

    def __init__(self, disk, shares, sticks=(), network=False, memory=2560):
        command = ["qemu-system-x86_64", "-enable-kvm", "-cpu", "host", "-smp", "3", "-m", str(memory),
                   "-display", "none", "-no-reboot", "-serial", "stdio", "-monitor", "none",
                   "-drive", f"file={disk},if=virtio,cache=unsafe", "-device", "qemu-xhci,id=xhci",
                   "-device", "usb-hub,bus=xhci.0,port=1"]
        for name, value in {"firstboot.locale": "C.UTF-8", "firstboot.timezone": "UTC", "firstboot.keymap": "us",
                            "passwd.shell.root": "/bin/bash", "passwd.plaintext-password.root": PASSWORD}.items():
            command += ["-smbios", f"type=11,value=io.systemd.credential:{name}={value}"]
        command += ["-nic", "user,model=virtio-net-pci" if network else "none"]
        for index, stick in enumerate(sticks):
            command += ["-drive", f"if=none,id=stick{index},file={stick},format=raw,cache=unsafe,discard=unmap",
                        "-device", f"usb-storage,bus=xhci.0,port={index + 2},drive=stick{index},"
                                   f"serial=SIMULATED{index},removable=on"]
        for tag, path in shares.items():
            command += ["-virtfs", f"local,path={path},mount_tag={tag},security_model=none,id={tag}"]
        self.process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                        stderr=subprocess.STDOUT)
        self.output = b""

    def wait_for(self, pattern, timeout):
        limit = time.monotonic() + timeout
        while not (match := re.search(pattern, self.output)):
            left = limit - time.monotonic()
            if left <= 0 or not select.select([self.process.stdout], [], [], left)[0]:
                raise TimeoutError(f"{pattern!r} not received:\n" + self.output[-3000:].decode(errors="replace"))
            data = self.process.stdout.read1(65536)
            if not data:
                raise ConnectionError(self.output[-3000:].decode(errors="replace"))
            self.output += data
        text, self.output = self.output[:match.start()], self.output[match.end():]
        return text.decode(errors="replace"), match

    def login(self):
        while self.wait_for(rb"login: |any key to proceed|to skip[^\n]*: ", 90)[1][0] != b"login: ":
            self.send("")
        self.send("root")
        if self.wait_for(rb"# |Password: ", 30)[1][0] != b"# ":
            self.send(PASSWORD)
            self.wait_for(rb"# ", 30)
        self.run("stty -echo cols 200; bind 'set enable-bracketed-paste off'; export PS1=; dmesg -n 1", 20)

    def send(self, line):
        self.process.stdin.write(line.encode() + b"\n")
        self.process.stdin.flush()

    def run(self, command, timeout=60, check=True):
        self.send(f"{command}; echo \"<<$?\"\">>\"")
        text, match = self.wait_for(rb"<<(\d+)>>", timeout)
        if check and match[1] != b"0":
            raise RuntimeError(f"{command}\n{text[-4000:]}")
        return text.replace("\r", ""), int(match[1])

    def stop(self):
        try:
            self.send("poweroff -f")
            self.process.wait(20)
        except (subprocess.TimeoutExpired, OSError):
            self.process.kill()


def prepare(work):
    ready = work / "prepared.qcow2"
    if ready.exists():
        return ready
    image = work / "debian.qcow2"
    if not image.exists():
        urllib.request.urlretrieve(IMAGE, image)
    partial = work / "partial.qcow2"
    shutil.copy(image, partial)
    subprocess.run(["qemu-img", "resize", "-q", partial, "8G"], check=True)
    machine = Machine(partial, {}, network=True)
    try:
        machine.login()
        machine.run("export DEBIAN_FRONTEND=noninteractive; apt-get -q update >/dev/null && "
                    "apt-get -qy install fdisk >/dev/null 2>&1", 180)
        machine.run("echo ', +' | sfdisk --no-reread --force -N 1 /dev/vda; partx -u /dev/vda; resize2fs /dev/vda1", 60)
        machine.run(f"apt-get -qy install --no-install-recommends {' '.join(PACKAGES.split())} >/dev/null 2>&1", 600)
        machine.run("systemctl enable udisks2 >/dev/null 2>&1; sync", 60)
    finally:
        machine.stop()
    partial.rename(ready)
    return ready


def run_group(work, programs, name, iso):
    disk = work / f"{name}.qcow2"
    subprocess.run(["qemu-img", "create", "-q", "-f", "qcow2", "-b", prepare(work), "-F", "qcow2", disk], check=True)
    sticks = []
    for index, size in enumerate(("6G", "600M")):
        stick = work / f"{name}-stick{index}.img"
        stick.unlink(missing_ok=True)
        subprocess.run(["truncate", "-s", size, stick], check=True)
        sticks.append(stick)
    shares = {"programs": programs, "tests": pathlib.Path(__file__).resolve().parent}
    if iso:
        shares["images"] = iso.parent
    machine = Machine(disk, shares, sticks)
    try:
        machine.login()
        for tag in shares:
            machine.run(f"mkdir -p /mnt/{tag} && mount -t 9p -o trans=virtio,ro,msize=524288 {tag} /mnt/{tag}", 20)
        machine.run("mkdir -p /opt/usk && cp /mnt/programs/usb-swiss-knife-{cli,helper} /opt/usk/", 60)
        image = f"/mnt/images/{iso.name}" if iso else ""
        text, code = machine.run(f"ISO={image} bash /mnt/tests/scenarios.sh {name} 2>&1", 900, check=False)
        return name, code, text.strip()
    except (TimeoutError, RuntimeError, ConnectionError) as error:
        return name, 1, str(error)
    finally:
        machine.stop()
        disk.unlink(missing_ok=True)


def keys(text):
    """Commands of the monitor of QEMU that type a line."""
    names = {" ": "spc", "/": "slash", "-": "minus", ".": "dot", ";": "semicolon", "\n": "ret"}
    return "".join(f"sendkey {names.get(character, character)}\n" for character in text)


def boot(disk, bios, screenshot, seconds, command_line):
    """Starts a computer whose only disk is the USB drive, then saves an image of its screen.

    The drive is modified only when a command line is typed: this verifies the persistence.
    """
    command = ["qemu-system-x86_64", "-enable-kvm", "-cpu", "host", "-m", "2048", "-display", "none",
               "-monitor", "stdio", "-nic", "none", "-device", "qemu-xhci,id=xhci",
               "-drive", f"if=none,id=stick,file={disk},format=raw,snapshot={'off' if command_line else 'on'}",
               "-device", "usb-storage,bus=xhci.0,drive=stick,bootindex=1"]
    if not bios:
        command += ["-drive", f"if=pflash,format=raw,readonly=on,file={FIRMWARE}"]
    process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL)
    if command_line:
        time.sleep(20)
        for text, pause in (("\n", seconds), (command_line + "\n", 8)):
            for key in keys(text).splitlines(keepends=True):
                process.stdin.write(key.encode())
                process.stdin.flush()
                time.sleep(0.15)
            time.sleep(pause)
    else:
        time.sleep(seconds)
    process.communicate(f"screendump {screenshot}\nquit\n".encode(), timeout=20)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--work", type=pathlib.Path, required=True)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("prepare")
    run = commands.add_parser("run")
    run.add_argument("programs", type=pathlib.Path)
    run.add_argument("names", nargs="*", default=GROUPS)
    run.add_argument("--iso", type=pathlib.Path, help="Debian Live image, for the live drive")
    run.add_argument("--jobs", type=int, default=3)
    start = commands.add_parser("boot")
    start.add_argument("disk", type=pathlib.Path)
    start.add_argument("--bios", action="store_true")
    start.add_argument("--screenshot", default="screen.ppm")
    start.add_argument("--seconds", type=int, default=50)
    start.add_argument("--type", help="choose the first entry of the menu, then type this command")
    options = parser.parse_args()
    options.work.mkdir(parents=True, exist_ok=True)
    if options.command == "prepare":
        print(prepare(options.work))
        return 0
    if options.command == "boot":
        boot(options.disk, options.bios, options.screenshot, options.seconds, options.type)
        return 0
    prepare(options.work)
    failures = 0
    with concurrent.futures.ThreadPoolExecutor(options.jobs) as pool:
        tasks = [pool.submit(run_group, options.work, options.programs.resolve(), name,
                             options.iso and options.iso.resolve()) for name in options.names or GROUPS]
        for task in concurrent.futures.as_completed(tasks):
            name, code, text = task.result()
            print(f"==== {name}: {'passed' if code == 0 else 'FAILED'}\n{text}", flush=True)
            failures += code != 0
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
