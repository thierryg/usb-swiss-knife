#!/usr/bin/env bash
# Installs USB Swiss Knife: detects the distribution and the desktop, installs the
# dependencies, builds the program and installs it. Every action is recorded in a journal
# that uninstall.sh uses to undo it.
set -Eeuo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
SOURCE_DIR="$(dirname -- "$SCRIPT_DIR")"
# shellcheck source=scripts/lib/common.sh
source "$SCRIPT_DIR/lib/common.sh"

usage() {
    cat <<'TEXT'
Usage: scripts/install.sh [options]

Options:
  --prefix DIR      Install in another directory than /usr/local
  --no-deps         Do not install any package
  --minimal         Only the packages that the program needs to start and to work on
                    drives: no forensic tool, telephone, printer, GParted or GNOME Disks
  --deps-only       Install the packages, then exit (to develop the program)
  --with-tests      Build and run the tests before installing
  --yes             Accept the default answer to every question
  --dry-run         Show the commands without running them
  --detect          Show the detected system, then exit
  --help            Show this help
TEXT
}

PREFIX=/usr/local
WITH_DEPS=1
GROUPS_WANTED=(build runtime storage forensics devices tools)
WITH_TESTS=0
DETECT_ONLY=0
DEPS_ONLY=0
BUILD_DIR=""

parse_arguments() {
    while (($#)); do
        case "$1" in
            --prefix)
                [[ "${2:-}" == /?* && "$2" != *[[:space:]]* ]] ||
                    die "--prefix needs an absolute path without spaces."
                PREFIX="${2%/}"
                shift ;;
            --no-deps) WITH_DEPS=0 ;;
            --minimal) GROUPS_WANTED=(build runtime storage) ;;
            --deps-only) DEPS_ONLY=1 ;;
            --with-tests) WITH_TESTS=1 ;;
            --yes | -y) ASSUME_YES=1 ;;
            --dry-run) DRY_RUN=1 ;;
            --detect) DETECT_ONLY=1 ;;
            --help | -h)
                usage
                exit 0 ;;
            *) die "Unknown option: $1 (see --help)" ;;
        esac
        shift
    done
}

cleanup() {
    [[ -z "$BUILD_DIR" ]] || rm -rf -- "$BUILD_DIR"
}

on_error() {
    printf 'Error: the installation stopped (%s, line %s).\n' "$1" "$2" >&2
    printf 'Run scripts/uninstall.sh to undo the steps already done.\n' >&2
}

# RHEL, Rocky Linux and AlmaLinux provide Qt 6 headers in optional repositories.
enable_enterprise_repositories() {
    is_enterprise_linux || return 0
    if ! dnf -q repolist --enabled | grep -E '^(crb|codeready-builder)' >/dev/null; then
        info "Enabling the CodeReady Builder repository"
        if [[ "$DISTRO_ID" == rhel ]]; then
            as_root subscription-manager repos --enable \
                "codeready-builder-for-rhel-${DISTRO_VERSION%%.*}-$(uname -m)-rpms"
        else
            package_installed dnf-plugins-core || install_packages dnf-plugins-core
            as_root dnf config-manager --set-enabled crb
            record repository crb
        fi
    fi
    if ! package_installed epel-release; then
        info "Enabling the EPEL repository"
        if [[ "$DISTRO_ID" == rhel ]]; then
            install_packages "https://dl.fedoraproject.org/pub/epel/epel-release-latest-${DISTRO_VERSION%%.*}.noarch.rpm"
        else
            install_packages epel-release
        fi
    fi
}

# Qt needs these USE flags. The desktop profiles already enable them.
configure_portage() {
    [[ "$DISTRO_FAMILY" == gentoo ]] || return 0
    local directory=/etc/portage/package.use
    local flags="dev-qt/qtbase dbus gui network widgets"$'\n'"dev-qt/qttools linguist"
    [[ -e "$directory/$APP_ID" ]] && return 0
    if [[ -f "$directory" ]]; then
        warn "$directory is a file, so it was not modified. Check that it contains: $flags"
        return 0
    fi
    info "Setting USE flags in $directory/$APP_ID"
    if [[ "$DRY_RUN" == 1 ]]; then
        detail "[dry-run] $flags"
        return 0
    fi
    record file "$directory/$APP_ID"
    "${SUDO[@]}" mkdir -p "$directory"
    printf '%s\n' "$flags" | "${SUDO[@]}" tee "$directory/$APP_ID" >/dev/null
}

install_dependencies() {
    if [[ "$WITH_DEPS" == 0 ]]; then
        info "Skipping the packages (--no-deps)"
        return 0
    fi
    if [[ "$DISTRO_FAMILY" == unknown ]]; then
        warn "This distribution is not supported by the automatic installation of packages."
        detail "Install polkit, UDisks2, cryptsetup, a C++23 compiler, CMake 3.22, Qt 6.2 (Widgets,"
        detail "DBus, Svg, Network, Linguist), libarchive, OpenSSL and libudev with their headers."
        detail "The mkfs programs, GRUB, wimlib, sg3_utils, The Sleuth Kit, GParted and GNOME Disks are"
        detail "recommended. Then run this script again with --no-deps."
        exit 1
    fi

    local before after
    before="$(list_installed_packages)"
    info "Searching for packages"
    enable_enterprise_repositories
    configure_portage
    refresh_packages
    resolve_packages "${GROUPS_WANTED[@]}"
    local entry
    for entry in "${PACKAGES_UNAVAILABLE[@]}"; do
        warn "Not available in the repositories: $entry"
    done
    if ((${#PACKAGES_MISSING[@]} == 0)); then
        detail "Every available dependency is already installed."
    else
        detail "To install: ${PACKAGES_MISSING[*]}"
        ask "Install these ${#PACKAGES_MISSING[@]} packages?" y || die "Cancelled."
        local -a kept
        mapfile -t kept < <(list_kept_configurations)
        record configuration "${kept[@]}"
        install_packages "${PACKAGES_MISSING[@]}"
    fi
    if [[ "$DRY_RUN" == 0 ]]; then
        after="$(list_installed_packages)"
        local -a added
        mapfile -t added < <(LC_ALL=C comm -13 <(printf '%s\n' "$before") <(printf '%s\n' "$after"))
        record package "${added[@]}"
    fi
}

check_build_requirements() {
    detect_build_environment
    [[ "$DRY_RUN" == 1 ]] && return 0
    [[ -n "$CXX_COMPILER" ]] || die "No compiler supports C++23. GCC 12 or later is required."
    version_at_least "$CMAKE_VERSION" 3.22 ||
        die "CMake 3.22 or later is required (found: ${CMAKE_VERSION:-none})."
    version_at_least "$QT_VERSION" 6.2 ||
        die "Qt 6.2 or later is required (found: ${QT_VERSION:-none})."
    local free
    free="$(df -Pm "${TMPDIR:-/tmp}" | awk 'NR == 2 { print $4 }')"
    ((free > 500)) || die "The build needs 500 MB in ${TMPDIR:-/tmp} (available: $free MB)."
}

build_and_install() {
    info "Building with ${CXX_COMPILER:-the default compiler}, $BUILD_JOBS jobs"
    BUILD_DIR="$(mktemp -d)"
    local tests=OFF
    [[ "$WITH_TESTS" == 1 ]] && tests=ON
    run cmake -S "$SOURCE_DIR" -B "$BUILD_DIR" -G "$BUILD_GENERATOR" \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        ${CXX_COMPILER:+-DCMAKE_CXX_COMPILER="$CXX_COMPILER"} \
        -DUSK_BUILD_TESTS="$tests"
    run cmake --build "$BUILD_DIR" --parallel "$BUILD_JOBS"
    if [[ "$WITH_TESTS" == 1 ]]; then
        run ctest --test-dir "$BUILD_DIR" --parallel "$BUILD_JOBS" --output-on-failure
    fi

    info "Installing in $PREFIX"
    local share="$PREFIX/share/$APP_ID"
    # The sources can be on a file system that root cannot read, such as sshfs or
    # NFS. The user therefore prepares every file in the build directory, and
    # administrator rights are only used to copy from there.
    local stage="$BUILD_DIR/stage" file
    run env DESTDIR="$stage" cmake --install "$BUILD_DIR"
    run install -Dm755 "$SCRIPT_DIR/uninstall.sh" "$stage$share/uninstall.sh"
    run install -Dm644 "$SCRIPT_DIR/lib/common.sh" "$stage$share/lib/common.sh"
    if [[ "$DRY_RUN" == 1 ]]; then
        detail "[dry-run] copy the prepared files to $PREFIX"
    else
        local -a files
        mapfile -t files < <(cd "$stage" && find . -type f | sed 's/^\.//')
        # Record before copying: an interrupted copy can then be undone too.
        record prefix "$PREFIX"
        record file "${files[@]}"
        for file in "${files[@]}"; do
            "${SUDO[@]}" install -D -m "$(stat -c %a "$stage$file")" "$stage$file" "$file"
        done
    fi

    if command -v update-desktop-database >/dev/null; then
        run "${SUDO[@]}" update-desktop-database -q "$PREFIX/share/applications" || true
    fi
    # A desktop that is already running only reads the icons again when the date of this directory changes.
    # Otherwise, the dock shows a generic icon until the next session.
    if [[ "$DRY_RUN" == 1 || -d "$PREFIX/share/icons/hicolor" ]]; then
        run "${SUDO[@]}" touch "$PREFIX/share/icons/hicolor" || true
    fi
    if command -v gtk-update-icon-cache >/dev/null && [[ -e "$PREFIX/share/icons/hicolor/index.theme" ]]; then
        run "${SUDO[@]}" gtk-update-icon-cache -qtf "$PREFIX/share/icons/hicolor" || true
    fi
}

# Shows what the program can use, with its own diagnostic.
show_tools() {
    [[ "$DRY_RUN" == 0 ]] || return 0
    info "Programs used by USB Swiss Knife"
    "$PREFIX/bin/usb-swiss-knife-cli" doctor | sed 's/^/    /' || true
    case "$DESKTOP_NAME" in
        none) detail "No desktop session was detected: the command usb-swiss-knife-cli works without one." ;;
        *) if ! pgrep -f 'polkit.*(agent|gnome|kde|mate|lxqt)|gnome-shell|cinnamon' >/dev/null 2>&1; then
            warn "No authentication agent of polkit was found: $DESKTOP_NAME needs one to ask for the password."
        fi ;;
    esac
}

main() {
    parse_arguments "$@"
    trap cleanup EXIT
    detect_distribution
    detect_desktop
    detect_init
    detect_build_environment
    print_detection
    [[ "$DETECT_ONLY" == 1 ]] && return 0

    trap 'on_error "${BASH_SOURCE[0]##*/}" "$LINENO"' ERR
    setup_privileges
    set_journal
    install_dependencies
    [[ "$DEPS_ONLY" == 0 ]] || return 0
    check_build_requirements
    build_and_install
    show_tools

    info "USB Swiss Knife is installed"
    detail "Start it from the application menu, or run: $PREFIX/bin/usb-swiss-knife"
    detail "To remove it, run: $PREFIX/share/$APP_ID/uninstall.sh"
}

main "$@"
