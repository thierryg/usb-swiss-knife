#!/usr/bin/env bash
# Installs, uses and removes USB Swiss Knife as root in a disposable container, which has no
# access to the drives of the computer. The operations on drives are tested in a virtual
# machine (tests/simulation).
#
# Usage: tests/scripts/test_container.sh IMAGE [install.sh options...]
# The variable CPUS limits the processors, for example CPUS=0-3.
set -Eeuo pipefail

if [[ "${1:-}" != --inside ]]; then
    IMAGE="${1:?Usage: $0 IMAGE [install.sh options]}"
    shift
    cd "$(dirname "$0")/../.."
    # The sources are sent through a pipe: the Docker service cannot always read the file
    # system of the user (sshfs, NFS).
    tar -c --exclude=.git --exclude='./build*' --exclude=./docs --exclude=__pycache__ . |
        docker run --rm -i --tmpfs /sys/bus/usb ${CPUS:+--cpuset-cpus "$CPUS"} \
            "$IMAGE" bash -c '
                command -v tar >/dev/null || dnf install -y -q tar >/dev/null
                mkdir /work && tar -x -C /work && cd /work &&
                exec bash tests/scripts/test_container.sh --inside "$@"' _ "$@"
    exit
fi
shift
# shellcheck source=scripts/lib/common.sh
source scripts/lib/common.sh
trap 'printf "FAIL line %s\n" "$LINENO"; tail -n 40 /tmp/install.log 2>/dev/null' ERR

ok() { printf 'ok   %s\n' "$*"; }
inventory() { # Files outside of the package manager.
    find /usr/local /etc /usr/share/polkit-1/actions /var/lib "$HOME" \
        \( -iname '*usb-swiss-knife*' -o -iname '*usbswissknife*' \) 2>/dev/null | sort
}

detect_distribution
if [[ "$DISTRO_FAMILY" == gentoo && ! -d /var/db/repos/gentoo/dev-vcs ]]; then
    # The images have no package tree. Binary packages avoid hours of compilation.
    emerge-webrsync -q >/dev/null 2>&1
    getuto >/dev/null 2>&1 || true
    # Portage cannot create its namespaces in a container.
    export FEATURES="getbinpkg -ipc-sandbox -network-sandbox -pid-sandbox -mount-sandbox -sandbox -usersandbox"
fi
PACKAGES_BEFORE="$(list_installed_packages)"
scripts/install.sh --yes "$@" >/tmp/install.log 2>&1 </dev/null
grep '^Warning' /tmp/install.log || true
ok "installation on $DISTRO_NAME"

cli=/usr/local/bin/usb-swiss-knife-cli
"$cli" doctor >/tmp/doctor.txt || true
grep -iE 'missing|not installed' /tmp/doctor.txt | sed 's/^/     /' || true
"$cli" filesystems | grep exfat >/dev/null
ok "the command line works"
bash tests/scripts/test_cli.sh "$cli" >/tmp/cli.log || { cat /tmp/cli.log; exit 1; }
ok "tests of the command line"

helper="$(sed -n 's|.*exec.path">\(.*\)</annotate>|\1|p' /usr/share/polkit-1/actions/io.github.thierryg.usbswissknife.policy)"
[[ -x "$helper" && "$(stat -c '%U %a' "$helper")" == "root 755" ]]
ok "the policy leads to the helper, which only root can modify"
if echo '{"operation":"shell"}' | "$helper" >/tmp/helper.log 2>&1; then
    echo "FAIL the helper accepted an unknown operation"
    exit 1
fi
ok "the helper refuses an unknown operation"

if QT_QPA_PLATFORM=offscreen timeout 10 /usr/local/bin/usb-swiss-knife >/dev/null 2>&1; then
    echo "FAIL the interface runs as root"
    exit 1
fi
ok "the interface refuses to run as root"
useradd -m tester
for language in en fr ja; do
    su tester -s /bin/bash -c '
        mkdir -p ~/.config/usb-swiss-knife
        printf "[General]\nlanguage=%s\n" "$0" >~/.config/usb-swiss-knife/usb-swiss-knife.conf
        status=0
        QT_QPA_PLATFORM=offscreen timeout 4 /usr/local/bin/usb-swiss-knife >/tmp/gui.log 2>&1 || status=$?
        [[ "$status" == 124 ]]' "$language" || { cat /tmp/gui.log; exit 1; }
done
ok "the interface starts with the account of a user"
userdel -r tester 2>/dev/null

/usr/local/share/usb-swiss-knife/uninstall.sh --yes >/tmp/uninstall.log 2>&1 </dev/null ||
    { cat /tmp/uninstall.log; exit 1; }
grep '^Warning' /tmp/uninstall.log || true
[[ -z "$(inventory)" ]] || { inventory; exit 1; }
ok "nothing remains after the removal"
DIFFERENCE="$(LC_ALL=C comm -3 <(printf '%s\n' "$PACKAGES_BEFORE") <(list_installed_packages))"
[[ -z "$DIFFERENCE" ]] || { printf 'Packages that differ:\n%s\n' "$DIFFERENCE"; exit 1; }
ok "the packages are the same as before"
