#!/usr/bin/env bash
# Destructive scenarios. Started by vm.py as root, in a virtual machine only.
set -uo pipefail

[[ "$(systemd-detect-virt)" == kvm ]] || { echo "Refusing to run outside of the virtual machine."; exit 1; }
CLI=/opt/usk/usb-swiss-knife-cli
FAILURES=0
KEY=/run/passphrase
OTHER_KEY=/run/other
printf 'correct horse battery\n' >"$KEY"
printf 'another long phrase\n' >"$OTHER_KEY"

check() { # check DESCRIPTION COMMAND...: the previous output stays in /tmp/previous.
    local description="$1" start=$SECONDS
    shift
    mv -f /tmp/output /tmp/previous 2>/dev/null
    if "$@" >/tmp/output 2>&1; then
        printf 'ok   %s (%s s)\n' "$description" "$((SECONDS - start))"
    else
        printf 'FAIL %s\n' "$description"
        tail -n 25 /tmp/output | sed 's/^/     /'
        FAILURES=$((FAILURES + 1))
    fi
}
refuse() { # refuse DESCRIPTION TEXT COMMAND...: the command must fail with this message.
    local description="$1" text="$2"
    shift 2
    if ! "$@" >/tmp/output 2>&1 && grep -q -- "$text" /tmp/output; then
        printf 'ok   %s\n' "$description"
    else
        printf 'FAIL %s\n' "$description"
        tail -n 25 /tmp/output | sed 's/^/     /'
        FAILURES=$((FAILURES + 1))
    fi
}
usk() { "$CLI" --yes "$@"; }
drive() { # drive NUMBER: node of a simulated drive.
    lsblk -dnpo NAME,SERIAL | awk -v serial="SIMULATED$1" '$2 == serial { print $1 }'
}
value() { blkid --probe -o value -s "$1" "$2"; }
equals() { [[ "$1" == "$2" ]] || { printf 'expected "%s", got "%s"\n' "$2" "$1"; return 1; }; }
settle() { udevadm settle -t 20; }
use() { # use NODE [TYPE]: mounts the volume, writes a file, reads it again.
    mkdir -p /mnt/use
    mount ${2:+-t "$2"} "$1" /mnt/use && head -c 300000 /dev/urandom >/mnt/use/file && cp /mnt/use/file /tmp/copy &&
        umount /mnt/use && mount ${2:+-t "$2"} "$1" /mnt/use && cmp /mnt/use/file /tmp/copy
    local status=$?
    umount /mnt/use
    return $status
}
A="$(drive 0)" B="$(drive 1)"
[[ -b "$A" && -b "$B" ]] || { echo "The simulated drives are missing."; lsblk; exit 1; }

group_filesystems() {
    check "the drives are listed with their port" bash -c "'$CLI' drives | grep -E '^$A .*port [0-9]+-[0-9.]+'"
    local fs mounted label
    for fs in vfat exfat ntfs ext4 ext3 ext2 btrfs xfs f2fs udf; do
        label="Key$fs"
        check "format $fs" usk format "$A" --fs "$fs" --label "$label"
        settle
        mounted="$fs"
        [[ "$fs" == ntfs ]] && mounted=ntfs-3g
        [[ "$fs" == vfat ]] && label="${label^^}"
        check "$fs: type" equals "$(value TYPE "${A}1")" "$fs"
        # The tools of FAT convert the name to upper case or keep it.
        check "$fs: name" equals "$(value LABEL "${A}1" | tr '[:lower:]' '[:upper:]')" "${label^^}"
        check "$fs: read and write" use "${A}1" "$mounted"
    done
    check "format with options" usk format "$A" --fs ext4 --table mbr --label Options --option journal=no \
        --option block=1024 --option reserved=3
    check "ext4 without a journal" bash -c "! dumpe2fs -h ${A}1 2>/dev/null | grep has_journal"
    check "MBR table" equals "$(value PTTYPE "$A")" dos
    check "FAT with clusters of 32 KiB" usk format "$A" --fs vfat --option cluster=32768 --option serial=1234ABCD
    check "serial number" equals "$(value UUID "${A}1")" 1234-ABCD
    check "without a partition table" usk format "$A" --fs exfat --table none --label Whole
    check "the drive is the volume" equals "$(value TYPE "$A")" exfat
    check "several partitions" usk layout "$A" --part 512M,vfat,BOOT --part 1G,ext4,system --part rest,exfat,Files
    settle
    check "three partitions" equals "$(lsblk -nro TYPE "$A" | grep -c part)" 3
    check "third partition" use "${A}3" exfat
    check "delete a partition" usk delete-partition "$A" 2
    check "two partitions" equals "$(lsblk -nro TYPE "$A" | grep -c part)" 2
    check "add a partition in the free space" usk add-partition "$A" --fs btrfs --label again
    settle
    check "the new partition works" use "${A}2" btrfs
    check "format one partition" usk format-partition "$A" 3 --fs ntfs --label Win
    check "its neighbour is intact" equals "$(value LABEL "${A}1")" BOOT
    check "its type changed too" bash -c "sfdisk --part-type $A 3 | grep -i EBD0A0A2"
}

group_encryption() {
    check "LUKS2 with ext4 and a recovery key" usk format "$A" --fs ext4 --label secret --encrypt luks2 \
        --passphrase-file "$KEY" --recovery-key
    check "LUKS2 header" bash -c "cryptsetup luksDump ${A}1 | grep -E 'argon2id|^Version:.*2'"
    check "two keys" equals "$(cryptsetup luksDump "${A}1" | grep -cE '^ +[0-9]+: luks2')" 2
    check "the volume was closed" bash -c '! ls /dev/mapper/usk-* 2>/dev/null'
    check "it opens with the passphrase" bash -c "head -c -1 $KEY | cryptsetup open ${A}1 test --key-file -"
    check "it is usable" use /dev/mapper/test ext4
    cryptsetup close test
    check "add a passphrase" usk passphrase "$A" 1 add --passphrase-file "$KEY" --new-passphrase-file "$OTHER_KEY"
    check "the new passphrase works" bash -c "head -c -1 $OTHER_KEY | cryptsetup open --test-passphrase ${A}1 --key-file -"
    check "remove a passphrase" usk passphrase "$A" 1 remove --passphrase-file "$KEY"
    check "the removed passphrase is refused" bash -c "! head -c -1 $KEY | cryptsetup open --test-passphrase ${A}1 --key-file -"
    check "LUKS1" usk format "$A" --fs vfat --label OLD --encrypt luks1 --passphrase-file "$KEY"
    refuse "the last passphrase cannot be removed" "last passphrase" usk passphrase "$A" 1 remove --passphrase-file "$KEY"
    check "change the passphrase" usk passphrase "$A" 1 change --passphrase-file "$KEY" --new-passphrase-file "$OTHER_KEY"
    check "only the new one works" bash -c "head -c -1 $OTHER_KEY | cryptsetup open --test-passphrase ${A}1 --key-file - &&
        ! head -c -1 $KEY | cryptsetup open --test-passphrase ${A}1 --key-file -"

    check "VeraCrypt with exFAT" usk format "$A" --fs exfat --label Vera --encrypt veracrypt --passphrase-file "$KEY"
    check "cryptsetup recognizes the VeraCrypt header" \
        bash -c "cat $KEY | cryptsetup tcryptDump --veracrypt ${A}1 | grep -i xts"
    check "the backup header is valid too" \
        bash -c "cat $KEY | cryptsetup open --type tcrypt --veracrypt --tcrypt-backup --readonly ${A}1 test"
    cryptsetup close test
    check "a wrong passphrase is refused" bash -c "! cat $OTHER_KEY | cryptsetup open --type tcrypt --veracrypt ${A}1 bad"
    check "unlock the VeraCrypt volume" usk unlock "$A" 1 veracrypt --passphrase-file "$KEY"
    check "the VeraCrypt volume is usable" use "/dev/mapper/usk-$(basename "$A")1" exfat
    check "formatting closes the open volume" usk layout "$A" --part 300M,vfat,PUBLIC --part "rest,btrfs,private,luks2" \
        --passphrase-file "$KEY"
    settle
    check "public partition next to an encrypted one" equals "$(value TYPE "${A}1") $(value TYPE "${A}2")" "vfat crypto_LUKS"
}

group_images() {
    # A small hybrid image: a partition table and a file system.
    truncate -s 200M /tmp/disk.img
    echo 'type=c, bootable' | sfdisk -q /tmp/disk.img
    head -c 60M /dev/urandom | dd of=/tmp/disk.img bs=1M seek=20 conv=notrunc status=none
    local sum format
    sum="$(sha256sum /tmp/disk.img | cut -d' ' -f1)"
    check "write an image and verify it" usk write /tmp/disk.img "$B" --sha256 "$sum"
    check "the content is identical" cmp -n "$(stat -c %s /tmp/disk.img)" /tmp/disk.img "$B"
    refuse "a wrong checksum stops before the first write" "does not match" \
        usk write /tmp/disk.img "$B" --sha256 "${sum//[0-9]/0}"
    for format in gz xz zst; do
        case $format in
            gz) gzip -1 -c /tmp/disk.img >/tmp/disk.img.gz ;;
            xz) xz -0 -T0 -c /tmp/disk.img >/tmp/disk.img.xz ;;
            zst) zstd -q -c /tmp/disk.img >/tmp/disk.img.zst ;;
        esac
        blkdiscard -f "$B" 2>/dev/null
        check "write a compressed image ($format)" usk write "/tmp/disk.img.$format" "$B"
        check "the content is identical ($format)" cmp -n "$(stat -c %s /tmp/disk.img)" /tmp/disk.img "$B"
    done
    rm -f /tmp/disk.img.*
    truncate -s 700M /tmp/large.img
    refuse "an image that is too large" "The image needs" usk write /tmp/large.img "$B"
    check "acquire the drive" usk acquire "$B" /tmp/copy.img
    check "the copy is identical" cmp /tmp/copy.img "$B"
    check "the report has the right checksum" bash -c \
        "grep -q \"\$(sha256sum /tmp/copy.img | cut -d' ' -f1)\" /tmp/copy.img.json"
    refuse "an existing file is not replaced" "Cannot create" usk acquire "$B" /tmp/copy.img
    check "compare two images" "$CLI" compare /tmp/copy.img /tmp/copy.img
    rm -f /tmp/copy.img*

    # Forensics, from the deletion of files to their recovery.
    check "format for the recovery" usk format "$B" --fs vfat --label EVIDENCE
    settle
    mkdir -p /mnt/use && mount "${B}1" /mnt/use && mkdir /mnt/use/Reports
    # The programs of the system are real files with a known checksum.
    cp /usr/bin/sleep /mnt/use/Reports/sleep-program.bin
    echo 'contact: agent.smith@example.org' >/mnt/use/Reports/notes.txt
    sync && rm -r /mnt/use/Reports && umount /mnt/use
    check "acquire the evidence" usk acquire "$B" /tmp/evidence.img
    check "find the volume" bash -c "'$CLI' volumes /tmp/evidence.img | grep vfat"
    check "recover the deleted files with their names" bash -c \
        "'$CLI' deleted /tmp/evidence.img /tmp/recovered && cmp /usr/bin/sleep /tmp/recovered/Reports/sleep-program.bin"
    check "recover a file from its content" bash -c \
        "'$CLI' carve /tmp/evidence.img /tmp/carved --type elf && cat /tmp/carved/elf/*.elf | cmp - /usr/bin/sleep"
    check "search an address in the deleted data" bash -c \
        "'$CLI' search /tmp/evidence.img email | grep agent.smith@example.org"
    check "delete the partition table" bash -c "dd if=/dev/zero of=/tmp/evidence.img bs=512 count=34 conv=notrunc status=none"
    check "find the lost volume" bash -c "'$CLI' volumes /tmp/evidence.img | grep LOST"

    if [[ -n "${ISO:-}" ]]; then
        check "inspect Debian Live" bash -c "'$CLI' inspect '$ISO' | grep -E 'Persistence: +yes'"
        check "prepare a volume" usk format "$A" --fs ext4 --label intact
        refuse "a partition that is too small is refused" "The files need" \
            usk live "$ISO" "$A" --persistence 4G --data
        check "the previous content is intact" equals "$(value LABEL "${A}1")" intact
        check "live drive with persistence and files" usk live "$ISO" "$A" --persistence 512M --data --label DEBIAN
        settle
        check "three partitions" equals "$(value TYPE "${A}1") $(value TYPE "${A}2") $(value TYPE "${A}3")" "vfat ext4 exfat"
        mount "${A}1" /mnt/use
        check "the menu enables the persistence" grep -rq 'boot=live.* persistence' /mnt/use/boot/grub
        check "GRUB for BIOS is installed" test -f /mnt/use/boot/grub/i386-pc/core.img
        umount /mnt/use
        mount "${A}2" /mnt/use
        check "persistence.conf" grep -qx '/ union' /mnt/use/persistence.conf
        umount /mnt/use
    fi
}

group_erasure() {
    local profile
    head -c 100M /dev/urandom | dd of="$B" bs=1M status=none
    for profile in clear random dod maximum; do
        check "erase: $profile" usk erase "$B" --profile "$profile"
    done
    check "the drive only contains zeros" cmp -n "$(blockdev --getsize64 "$B")" "$B" /dev/zero
    check "hardware erasure, or a clear explanation" usk erase "$B" --hardware
    check "certificate" bash -c "grep -q hardwareErase /tmp/previous"
    check "encrypted drive" usk format "$B" --fs ext4 --encrypt luks2 --passphrase-file "$KEY"
    settle
    check "erase the keys first" bash -c "'$CLI' --dry-run erase $B | grep luksErase"
    check "erase an encrypted drive" usk erase "$B" --profile random
    settle
    check "nothing is recognizable" equals "$(value TYPE "$B")" ""
    check "acquire the erased drive" usk acquire "$B" /tmp/erased.img
    check "the analysis finds no readable data" bash -c "'$CLI' map /tmp/erased.img | grep 'No readable data'"
    rm -f /tmp/erased.img*

    local fs
    for fs in vfat ext4; do
        check "$fs for the free space" usk format "$B" --fs $fs --label FREE
        settle
        mount "${B}1" /mnt/use 2>/dev/null || { mkdir -p /mnt/use; mount "${B}1" /mnt/use; }
        echo "this file stays" >/mnt/use/kept
        for _ in {1..20000}; do echo SECRET-CONTENT-0123456789; done >/mnt/use/deleted
        sync && rm /mnt/use/deleted && umount /mnt/use
        check "$fs: the deleted text can be found" grep -qa SECRET-CONTENT "${B}1"
        check "$fs: overwrite the free space" usk wipe-free "$B" 1
        check "$fs: the deleted text is gone" bash -c "! grep -qa SECRET-CONTENT ${B}1"
        mount "${B}1" /mnt/use
        check "$fs: the other file is intact" grep -qx "this file stays" /mnt/use/kept
        check "$fs: the space is free again" test "$(df --output=pcent /mnt/use | tail -n 1 | tr -dc 0-9)" -lt 10
        umount /mnt/use
    done
    check "capacity test" usk capacity "$B" --complete
    check "the drive is genuine" grep -q '"genuine": true' /tmp/previous
    check "benchmark" usk benchmark "$B"
}

group_safety() {
    refuse "the system disk is refused" "not connected by USB" usk format /dev/vda --fs ext4
    check "it is intact" findmnt / -no SOURCE
    check "prepare a drive" usk format "$A" --fs ext4 --label mounted
    settle
    mkdir -p /srv/data && mount "${A}1" /srv/data
    refuse "a drive that the system uses is refused" "The system uses this drive" usk format "$A" --fs vfat
    umount /srv/data
    mkdir -p /media/user/key && mount "${A}1" /media/user/key
    refuse "an open file stops the operation" "Close the files" \
        bash -c "exec 9>/media/user/key/open; '$CLI' --yes format $A --fs vfat"
    check "nothing was changed" equals "$(value LABEL "${A}1")" mounted
    check "a drive of the desktop is released" usk format "$A" --fs vfat --label AGAIN
    mkswap "${A}1" >/dev/null && swapon "${A}1"
    refuse "swap space is refused" "swap space" usk erase "$A"
    swapoff "${A}1"

    # Another drive took the name /dev/sdX after the selection.
    local request
    request='{"operation":"erase","profile":"clear","verify":false,"hardware":false,"device":{"node":"'$A'","usbId":"1-1","vendorProduct":"0000:0000","serial":"OTHER","size":"1000","diskSequence":"1"}}'
    refuse "another drive with the same name is refused" "is not the drive that you selected" \
        bash -c "echo '$request' | /opt/usk/usb-swiss-knife-helper; exit 1"
    refuse "an unknown operation is refused" "Unknown operation" \
        bash -c "echo '{\"operation\":\"shell\"}' | /opt/usk/usb-swiss-knife-helper; exit 1"
    refuse "the helper refuses the arguments" "no argument" /opt/usk/usb-swiss-knife-helper --help

    # A user cannot read a private file through the helper.
    useradd -m tester
    echo private >/root/private.img && chmod 600 /root/private.img
    refuse "a private file is not readable through the helper" "Permission denied" \
        env SUDO_UID="$(id -u tester)" "$CLI" --yes write /root/private.img "$A"
    refuse "nor writable" "Permission denied" env SUDO_UID="$(id -u tester)" "$CLI" --yes acquire "$B" /etc/created
    check "the copy belongs to the user" bash -c "install -d -o tester /tmp/tester &&
        SUDO_UID=$(id -u tester) '$CLI' --yes acquire $B /tmp/tester/copy.img && [[ \$(stat -c %U /tmp/tester/copy.img) == tester ]]"
    check "a new Linux volume belongs to the user" bash -c "SUDO_UID=$(id -u tester) '$CLI' --yes format $A --fs ext4 &&
        mkdir -p /mnt/use && mount ${A}1 /mnt/use && [[ \$(stat -c %U /mnt/use) == tester ]]; status=\$?; umount /mnt/use; exit \$status"

    # Closing the standard input cancels the operation.
    refuse "cancellation" "cancelled" timeout 60 bash -c "
        drive=\$('$CLI' drives --json | python3 -c 'import json, sys
drive = [d for d in json.load(sys.stdin) if d[\"identity\"][\"node\"] == \"$A\"][0]
print(json.dumps({\"operation\": \"erase\", \"profile\": \"vsitr\", \"verify\": True, \"hardware\": False, \"device\": drive[\"identity\"]}))')
        (echo \"\$drive\"; sleep 3) | /opt/usk/usb-swiss-knife-helper; exit 1"
    check "no directory and no volume is left" bash -c '[[ -z "$(ls -A /run/usb-swiss-knife 2>/dev/null)" ]] && ! ls /dev/mapper/usk-* 2>/dev/null'
    check "the operations are in the journal" bash -c "journalctl -t usb-swiss-knife-helper | grep -q 'started: erase'"
}

"group_${1:?Usage: scenarios.sh GROUP}"
printf '%s failures\n' "$FAILURES"
exit "$((FAILURES > 0))"
